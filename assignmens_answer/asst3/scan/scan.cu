#include <stdio.h>

#include <cuda.h>
#include <cuda_runtime.h>

#include <driver_functions.h>

#include <thrust/scan.h>
#include <thrust/device_ptr.h>
#include <thrust/device_malloc.h>
#include <thrust/device_free.h>

#include "CycleTimer.h"

#define THREADS_PER_BLOCK 256


// helper function to round an integer up to the next power of 2
static inline int nextPow2(int n) {
    n--;
    n |= n >> 1;
    n |= n >> 2;
    n |= n >> 4;
    n |= n >> 8;
    n |= n >> 16;
    n++;
    return n;
}

// ---------------------------------------------------------------------------
// Scan kernels
//
// These implement the upsweep / downsweep formulation of a work-efficient
// parallel scan.  Each launched thread performs one operation of the
// corresponding parallel_for loop; no thread is launched for work that does
// not exist.
// ---------------------------------------------------------------------------

__global__ void upsweepKernel(int* data, int numThreads, int two_d) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= numThreads)
        return;

    int two_dplus1 = 2 * two_d;
    int base = i * two_dplus1;
    int left = base + two_d - 1;
    int right = base + two_dplus1 - 1;
    data[right] += data[left];
}

__global__ void downsweepKernel(int* data, int numThreads, int two_d) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= numThreads)
        return;

    int two_dplus1 = 2 * two_d;
    int base = i * two_dplus1;
    int left = base + two_d - 1;
    int right = base + two_dplus1 - 1;

    int t = data[left];
    data[left] = data[right];
    data[right] += t;
}

__global__ void setLastToZeroKernel(int* data, int N) {
    data[N - 1] = 0;
}

// flags[i] is 1 when input[i] == input[i+1].  The final element is always 0
// because there is no following element.
__global__ void repeatFlagsKernel(const int* input, int* flags, int length) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= length)
        return;

    flags[i] = (i + 1 < length && input[i] == input[i + 1]) ? 1 : 0;
}

// Compact the indices whose flags are set using the exclusive-scan result as
// the output position.
__global__ void scatterRepeatsKernel(const int* flags, const int* scanResult,
                                     int* output, int length) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= length - 1)
        return;

    if (flags[i]) {
        output[scanResult[i]] = i;
    }
}

// exclusive_scan --
//
// Implementation of an exclusive scan on global memory array `input`,
// with results placed in global memory `result`.
//
// N is the logical size of the input and output arrays, however
// students can assume that both the start and result arrays we
// allocated with next power-of-two sizes as described by the comments
// in cudaScan().  This is helpful, since your parallel scan
// will likely write to memory locations beyond N, but of course not
// greater than N rounded up to the next power of 2.
//
// Also, as per the comments in cudaScan(), you can implement an
// "in-place" scan, since the timing harness makes a copy of input and
// places it in result
void exclusive_scan(int* input, int N, int* result)
{
    if (N <= 0) {
        return;
    }

    // The caller guarantees N is a power of two.  Work in-place on the
    // result buffer so the original input is left untouched.
    cudaMemcpy(result, input, sizeof(int) * N, cudaMemcpyDeviceToDevice);

    // Upsweep: reduce pairs at increasing distances.
    for (int two_d = 1; two_d < N; two_d *= 2) {
        int numThreads = N / (2 * two_d);
        int blocks = (numThreads + THREADS_PER_BLOCK - 1) / THREADS_PER_BLOCK;
        upsweepKernel<<<blocks, THREADS_PER_BLOCK>>>(result, numThreads, two_d);
    }

    // The exclusive scan starts with zero at the root (the last element).
    setLastToZeroKernel<<<1, 1>>>(result, N);

    // Downsweep: distribute the prefix sums back down the tree.
    for (int two_d = N / 2; two_d >= 1; two_d /= 2) {
        int numThreads = N / (2 * two_d);
        int blocks = (numThreads + THREADS_PER_BLOCK - 1) / THREADS_PER_BLOCK;
        downsweepKernel<<<blocks, THREADS_PER_BLOCK>>>(result, numThreads, two_d);
    }
}


//
// cudaScan --
//
// This function is a timing wrapper around the student's
// implementation of scan - it copies the input to the GPU
// and times the invocation of the exclusive_scan() function
// above. Students should not modify it.
double cudaScan(int* inarray, int* end, int* resultarray)
{
    int* device_result;
    int* device_input;
    int N = end - inarray;  

    // This code rounds the arrays provided to exclusive_scan up
    // to a power of 2, but elements after the end of the original
    // input are left uninitialized and not checked for correctness.
    //
    // Student implementations of exclusive_scan may assume an array's
    // allocated length is a power of 2 for simplicity. This will
    // result in extra work on non-power-of-2 inputs, but it's worth
    // the simplicity of a power of two only solution.

    int rounded_length = nextPow2(end - inarray);
    
    cudaMalloc((void **)&device_result, sizeof(int) * rounded_length);
    cudaMalloc((void **)&device_input, sizeof(int) * rounded_length);

    // For convenience, both the input and output vectors on the
    // device are initialized to the input values. This means that
    // students are free to implement an in-place scan on the result
    // vector if desired.  If you do this, you will need to keep this
    // in mind when calling exclusive_scan from find_repeats.
    cudaMemcpy(device_input, inarray, (end - inarray) * sizeof(int), cudaMemcpyHostToDevice);
    cudaMemcpy(device_result, inarray, (end - inarray) * sizeof(int), cudaMemcpyHostToDevice);

    double startTime = CycleTimer::currentSeconds();

    exclusive_scan(device_input, N, device_result);

    // Wait for completion
    cudaDeviceSynchronize();
    double endTime = CycleTimer::currentSeconds();
       
    cudaMemcpy(resultarray, device_result, (end - inarray) * sizeof(int), cudaMemcpyDeviceToHost);

    double overallDuration = endTime - startTime;
    return overallDuration; 
}


// cudaScanThrust --
//
// Wrapper around the Thrust library's exclusive scan function
// As above in cudaScan(), this function copies the input to the GPU
// and times only the execution of the scan itself.
//
// Students are not expected to produce implementations that achieve
// performance that is competition to the Thrust version, but it is fun to try.
double cudaScanThrust(int* inarray, int* end, int* resultarray) {

    int length = end - inarray;
    thrust::device_ptr<int> d_input = thrust::device_malloc<int>(length);
    thrust::device_ptr<int> d_output = thrust::device_malloc<int>(length);
    
    cudaMemcpy(d_input.get(), inarray, length * sizeof(int), cudaMemcpyHostToDevice);

    double startTime = CycleTimer::currentSeconds();

    thrust::exclusive_scan(d_input, d_input + length, d_output);

    cudaDeviceSynchronize();
    double endTime = CycleTimer::currentSeconds();
   
    cudaMemcpy(resultarray, d_output.get(), length * sizeof(int), cudaMemcpyDeviceToHost);

    thrust::device_free(d_input);
    thrust::device_free(d_output);

    double overallDuration = endTime - startTime;
    return overallDuration; 
}


// find_repeats --
//
// Given an array of integers `device_input`, returns an array of all
// indices `i` for which `device_input[i] == device_input[i+1]`.
//
// Returns the total number of pairs found
int find_repeats(int* device_input, int length, int* device_output) {
    if (length <= 1) {
        return 0;
    }

    // The scan requires a power-of-two sized array.  The caller has already
    // allocated the input/output arrays with that rounded-up size.
    int rounded_length = nextPow2(length);

    int* device_flags = nullptr;
    int* device_scan = nullptr;
    cudaMalloc((void**)&device_flags, sizeof(int) * rounded_length);
    cudaMalloc((void**)&device_scan, sizeof(int) * rounded_length);

    // Compute the repeat flags for the real elements.  Elements beyond
    // `length` are cleared so they do not contribute to the scan.
    cudaMemset(device_flags, 0, sizeof(int) * rounded_length);
    int blocks = (length + THREADS_PER_BLOCK - 1) / THREADS_PER_BLOCK;
    repeatFlagsKernel<<<blocks, THREADS_PER_BLOCK>>>(
        device_input, device_flags, length);

    // Exclusive scan of the flags gives each repeat its output slot.
    exclusive_scan(device_flags, rounded_length, device_scan);

    // Scatter the indices of repeated elements into the output array.
    scatterRepeatsKernel<<<blocks, THREADS_PER_BLOCK>>>(
        device_flags, device_scan, device_output, length);

    // The total number of repeats is the exclusive prefix sum at the last
    // real element plus that element's own flag.
    int lastScan = 0;
    int lastFlag = 0;
    cudaMemcpy(&lastScan, device_scan + (length - 1), sizeof(int),
               cudaMemcpyDeviceToHost);
    cudaMemcpy(&lastFlag, device_flags + (length - 1), sizeof(int),
               cudaMemcpyDeviceToHost);

    cudaFree(device_flags);
    cudaFree(device_scan);

    return lastScan + lastFlag;
}


//
// cudaFindRepeats --
//
// Timing wrapper around find_repeats. You should not modify this function.
double cudaFindRepeats(int *input, int length, int *output, int *output_length) {

    int *device_input;
    int *device_output;
    int rounded_length = nextPow2(length);
    
    cudaMalloc((void **)&device_input, rounded_length * sizeof(int));
    cudaMalloc((void **)&device_output, rounded_length * sizeof(int));
    cudaMemcpy(device_input, input, length * sizeof(int), cudaMemcpyHostToDevice);

    cudaDeviceSynchronize();
    double startTime = CycleTimer::currentSeconds();
    
    int result = find_repeats(device_input, length, device_output);

    cudaDeviceSynchronize();
    double endTime = CycleTimer::currentSeconds();

    // set output count and results array
    *output_length = result;
    cudaMemcpy(output, device_output, length * sizeof(int), cudaMemcpyDeviceToHost);

    cudaFree(device_input);
    cudaFree(device_output);

    float duration = endTime - startTime; 
    return duration;
}



void printCudaInfo()
{
    int deviceCount = 0;
    cudaError_t err = cudaGetDeviceCount(&deviceCount);

    printf("---------------------------------------------------------\n");
    printf("Found %d CUDA devices\n", deviceCount);

    for (int i=0; i<deviceCount; i++)
    {
        cudaDeviceProp deviceProps;
        cudaGetDeviceProperties(&deviceProps, i);
        printf("Device %d: %s\n", i, deviceProps.name);
        printf("   SMs:        %d\n", deviceProps.multiProcessorCount);
        printf("   Global mem: %.0f MB\n",
               static_cast<float>(deviceProps.totalGlobalMem) / (1024 * 1024));
        printf("   CUDA Cap:   %d.%d\n", deviceProps.major, deviceProps.minor);
    }
    printf("---------------------------------------------------------\n"); 
}
