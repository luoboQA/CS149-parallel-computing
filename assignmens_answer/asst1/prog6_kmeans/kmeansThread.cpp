#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <thread>
#include <vector>

#include "CycleTimer.h"

using namespace std;

typedef struct {
  // Control work assignments
  int start, end;

  // Shared by all functions
  double *data;
  double *clusterCentroids;
  int *clusterAssignments;
  double *currCost;
  int M, N, K;

  // Threading information
  int threadId;
  int numThreads;
} WorkerArgs;


/**
 * Checks if the algorithm has converged.
 * 
 * @param prevCost Pointer to the K dimensional array containing cluster costs 
 *    from the previous iteration.
 * @param currCost Pointer to the K dimensional array containing cluster costs 
 *    from the current iteration.
 * @param epsilon Predefined hyperparameter which is used to determine when
 *    the algorithm has converged.
 * @param K The number of clusters.
 * 
 * NOTE: DO NOT MODIFY THIS FUNCTION!!!
 */
static bool stoppingConditionMet(double *prevCost, double *currCost,
                                 double epsilon, int K) {
  for (int k = 0; k < K; k++) {
    if (abs(prevCost[k] - currCost[k]) > epsilon)
      return false;
  }
  return true;
}

/**
 * Computes L2 distance between two points of dimension nDim.
 * 
 * @param x Pointer to the beginning of the array representing the first
 *     data point.
 * @param y Poitner to the beginning of the array representing the second
 *     data point.
 * @param nDim The dimensionality (number of elements) in each data point
 *     (must be the same for x and y).
 */
double dist(double *x, double *y, int nDim) {
  double accum = 0.0;
  for (int i = 0; i < nDim; i++) {
    double diff = x[i] - y[i];
    accum += diff * diff;
  }
  return sqrt(accum);
}

/**
 * Runs `worker` on each of the numThreads WorkerArgs, using the calling
 * thread as worker 0 and joining the spawned threads before returning.
 */
template <typename Worker>
static void runWorkers(WorkerArgs *args, Worker worker) {
  int numThreads = args->numThreads;
  std::vector<std::thread> workers;
  workers.reserve(numThreads - 1);

  for (int t = 1; t < numThreads; t++) {
    workers.emplace_back(worker, &args[t]);
  }
  worker(&args[0]);
  for (auto &w : workers) {
    w.join();
  }
}

/**
 * Assigns each data point to its "closest" cluster centroid.
 *
 * The data points are partitioned across threads.  Since each thread only
 * writes the assignment of the points it owns, no synchronization is needed.
 */
void computeAssignments(WorkerArgs *const args) {
  int numThreads = args->numThreads;

  auto worker = [numThreads](WorkerArgs *a) {
    int start = (a->M * a->threadId) / numThreads;
    int end = (a->M * (a->threadId + 1)) / numThreads;

    for (int m = start; m < end; m++) {
      double minDist = 1e30;
      int best = -1;

      for (int k = 0; k < a->K; k++) {
        double d = dist(&a->data[m * a->N],
                        &a->clusterCentroids[k * a->N], a->N);
        if (d < minDist) {
          minDist = d;
          best = k;
        }
      }

      a->clusterAssignments[m] = best;
    }
  };

  runWorkers(args, worker);
}

/**
 * Given the cluster assignments, computes the new centroid locations for
 * each cluster.
 *
 * Each thread accumulates partial sums for all clusters in a private buffer;
 * the buffers are reduced after all threads finish.  This avoids the write
 * conflicts that would occur if threads updated the centroids directly.
 */
void computeCentroids(WorkerArgs *const args) {
  int numThreads = args->numThreads;
  int K = args->K;
  int N = args->N;
  int KN = K * N;

  std::vector<double> partialSums(static_cast<size_t>(numThreads) * KN, 0.0);
  std::vector<int> partialCounts(static_cast<size_t>(numThreads) * K, 0);

  auto worker = [&](WorkerArgs *a) {
    double *sums = &partialSums[static_cast<size_t>(a->threadId) * KN];
    int *counts = &partialCounts[static_cast<size_t>(a->threadId) * K];

    int start = (a->M * a->threadId) / numThreads;
    int end = (a->M * (a->threadId + 1)) / numThreads;

    for (int m = start; m < end; m++) {
      int k = a->clusterAssignments[m];
      for (int n = 0; n < N; n++) {
        sums[k * N + n] += a->data[m * N + n];
      }
      counts[k]++;
    }
  };

  runWorkers(args, worker);

  for (int k = 0; k < K; k++) {
    int count = 0;
    for (int t = 0; t < numThreads; t++) {
      count += partialCounts[static_cast<size_t>(t) * K + k];
    }
    count = std::max(count, 1); // prevent divide by 0

    for (int n = 0; n < N; n++) {
      double sum = 0.0;
      for (int t = 0; t < numThreads; t++) {
        sum += partialSums[static_cast<size_t>(t) * KN + k * N + n];
      }
      args->clusterCentroids[k * N + n] = sum / count;
    }
  }
}

/**
 * Computes the per-cluster cost. Used to check if the algorithm has converged.
 *
 * As with the centroid computation, each thread builds a private cost array
 * which is reduced at the end.
 */
void computeCost(WorkerArgs *const args) {
  int numThreads = args->numThreads;
  int K = args->K;

  std::vector<double> partialCosts(static_cast<size_t>(numThreads) * K, 0.0);

  auto worker = [&](WorkerArgs *a) {
    double *costs = &partialCosts[static_cast<size_t>(a->threadId) * K];

    int start = (a->M * a->threadId) / numThreads;
    int end = (a->M * (a->threadId + 1)) / numThreads;

    for (int m = start; m < end; m++) {
      int k = a->clusterAssignments[m];
      costs[k] += dist(&a->data[m * a->N],
                       &a->clusterCentroids[k * a->N], a->N);
    }
  };

  runWorkers(args, worker);

  for (int k = 0; k < K; k++) {
    double total = 0.0;
    for (int t = 0; t < numThreads; t++) {
      total += partialCosts[static_cast<size_t>(t) * K + k];
    }
    args->currCost[k] = total;
  }
}

/**
 * Computes the K-Means algorithm, using std::thread to parallelize the work.
 *
 * @param data Pointer to an array of length M*N representing the M different N 
 *     dimensional data points clustered. The data is layed out in a "data point
 *     major" format, so that data[i*N] is the start of the i'th data point in 
 *     the array. The N values of the i'th datapoint are the N values in the 
 *     range data[i*N] to data[(i+1) * N].
 * @param clusterCentroids Pointer to an array of length K*N representing the K 
 *     different N dimensional cluster centroids. The data is laid out in
 *     the same way as explained above for data.
 * @param clusterAssignments Pointer to an array of length M representing the
 *     cluster assignments of each data point, where clusterAssignments[i] = j
 *     indicates that data point i is closest to cluster centroid j.
 * @param M The number of data points to cluster.
 * @param N The dimensionality of the data points.
 * @param K The number of cluster centroids.
 * @param epsilon The algorithm is said to have converged when
 *     |currCost[i] - prevCost[i]| < epsilon for all i where i = 0, 1, ..., K-1
 */
void kMeansThread(double *data, double *clusterCentroids, int *clusterAssignments,
               int M, int N, int K, double epsilon) {

  // Used to track convergence
  double *prevCost = new double[K];
  double *currCost = new double[K];

  // Choose a sensible number of worker threads.  Capping the thread count
  // avoids excessive oversubscription on machines with many cores.
  int numThreads = static_cast<int>(std::thread::hardware_concurrency());
  if (numThreads <= 0) {
    numThreads = 4;
  }
  numThreads = std::min(numThreads, 16);

  // The WorkerArgs array is used to pass inputs to and return output from
  // functions.
  std::vector<WorkerArgs> args(numThreads);
  for (int t = 0; t < numThreads; t++) {
    args[t].data = data;
    args[t].clusterCentroids = clusterCentroids;
    args[t].clusterAssignments = clusterAssignments;
    args[t].currCost = currCost;
    args[t].M = M;
    args[t].N = N;
    args[t].K = K;
    args[t].threadId = t;
    args[t].numThreads = numThreads;
  }

  // Initialize arrays to track cost
  for (int k = 0; k < K; k++) {
    prevCost[k] = 1e30;
    currCost[k] = 0.0;
  }

  /* Main K-Means Algorithm Loop */
  int iter = 0;
  while (!stoppingConditionMet(prevCost, currCost, epsilon, K)) {
    // Update cost arrays (for checking convergence criteria)
    for (int k = 0; k < K; k++) {
      prevCost[k] = currCost[k];
    }

    computeAssignments(&args[0]);
    computeCentroids(&args[0]);
    computeCost(&args[0]);

    iter++;
  }

  delete[] currCost;
  delete[] prevCost;
}
