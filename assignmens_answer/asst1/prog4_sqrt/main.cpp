#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <pthread.h>
#include <math.h>

#include "CycleTimer.h"
#include "sqrt_ispc.h"

using namespace ispc;

extern void sqrtSerial(int N, float startGuess, float* values, float* output);

static void verifyResult(int N, float* result, float* gold) {
    for (int i=0; i<N; i++) {
        if (fabs(result[i] - gold[i]) > 1e-4) {
            printf("Error: [%d] Got %f expected %f\n", i, result[i], gold[i]);
        }
    }
}

enum InputPattern {
    InputRandom,
    InputBest,
    InputWorst,
};

static const char* inputPatternName(InputPattern pattern) {
    switch (pattern) {
    case InputBest:  return "best (all values = 2.998)";
    case InputWorst: return "worst (2.998 every 8th element, 1.0 elsewhere)";
    default:         return "random (uniform in [0.001, 2.999])";
    }
}

static bool parseInputPattern(const char* text, InputPattern* pattern) {
    if (strcmp(text, "random") == 0) {
        *pattern = InputRandom;
        return true;
    }
    if (strcmp(text, "best") == 0) {
        *pattern = InputBest;
        return true;
    }
    if (strcmp(text, "worst") == 0) {
        *pattern = InputWorst;
        return true;
    }
    return false;
}

static void printUsage(const char* program) {
    fprintf(stderr,
            "Usage: %s [--input random|best|worst]\n"
            "  random  starter behavior, uniform random values in [0.001, 2.999]\n"
            "  best    every value is 2.998: identical iteration counts, no SIMD divergence\n"
            "  worst   2.998 at indices divisible by 8, 1.0 elsewhere: one long lane\n"
            "          per 8-wide AVX2 vector, so the loop runs with 1/8 utilization\n",
            program);
}

int main(int argc, char** argv) {

    const unsigned int N = 20 * 1000 * 1000;
    const float initialGuess = 1.0f;

    InputPattern pattern = InputRandom;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--input") == 0 || strcmp(argv[i], "-i") == 0) {
            if (i + 1 >= argc || !parseInputPattern(argv[++i], &pattern)) {
                fprintf(stderr, "Error: --input expects random, best, or worst\n\n");
                printUsage(argv[0]);
                return 1;
            }
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printUsage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Error: unknown argument '%s'\n\n", argv[i]);
            printUsage(argv[0]);
            return 1;
        }
    }

    float* values = new float[N];
    float* output = new float[N];
    float* gold = new float[N];

    printf("Input pattern: %s\n", inputPatternName(pattern));

    for (unsigned int i=0; i<N; i++)
    {
        if (pattern == InputBest) {
            // Every lane takes exactly the same number of Newton iterations,
            // so the SIMD lanes never diverge.
            values[i] = 2.998f;
        } else if (pattern == InputWorst) {
            // With 8-wide AVX2 lanes, each vector of eight consecutive
            // elements has exactly one long-running lane (index % 8 == 0)
            // and seven lanes that finish immediately (x = 1 takes 0
            // iterations).  The loop executes the long path with 1/8 of the
            // lanes active.
            values[i] = (i % 8 == 0) ? 2.998f : 1.0f;
        } else {
            // Starter behavior: uniform random values.
            values[i] = .001f + 2.998f * static_cast<float>(rand()) / RAND_MAX;
        }
    }

    // generate a gold version to check results
    for (unsigned int i=0; i<N; i++)
        gold[i] = sqrt(values[i]);

    //
    // And run the serial implementation 3 times, again reporting the
    // minimum time.
    //
    double minSerial = 1e30;
    for (int i = 0; i < 3; ++i) {
        double startTime = CycleTimer::currentSeconds();
        sqrtSerial(N, initialGuess, values, output);
        double endTime = CycleTimer::currentSeconds();
        minSerial = std::min(minSerial, endTime - startTime);
    }

    printf("[sqrt serial]:\t\t[%.3f] ms\n", minSerial * 1000);

    verifyResult(N, output, gold);

    //
    // Compute the image using the ispc implementation; report the minimum
    // time of three runs.
    //
    double minISPC = 1e30;
    for (int i = 0; i < 3; ++i) {
        double startTime = CycleTimer::currentSeconds();
        sqrt_ispc(N, initialGuess, values, output);
        double endTime = CycleTimer::currentSeconds();
        minISPC = std::min(minISPC, endTime - startTime);
    }

    printf("[sqrt ispc]:\t\t[%.3f] ms\n", minISPC * 1000);

    verifyResult(N, output, gold);

    // Clear out the buffer
    for (unsigned int i = 0; i < N; ++i)
        output[i] = 0;

    //
    // Tasking version of the ISPC code
    //
    double minTaskISPC = 1e30;
    for (int i = 0; i < 3; ++i) {
        double startTime = CycleTimer::currentSeconds();
        sqrt_ispc_withtasks(N, initialGuess, values, output);
        double endTime = CycleTimer::currentSeconds();
        minTaskISPC = std::min(minTaskISPC, endTime - startTime);
    }

    printf("[sqrt task ispc]:\t[%.3f] ms\n", minTaskISPC * 1000);

    verifyResult(N, output, gold);

    printf("\t\t\t\t(%.2fx speedup from ISPC)\n", minSerial/minISPC);
    printf("\t\t\t\t(%.2fx speedup from task ISPC)\n", minSerial/minTaskISPC);

    delete [] values;
    delete [] output;
    delete [] gold;

    return 0;
}
