#include <CoreGraphics/CoreGraphics.h>
#include <QuartzCore/CATransform3D.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The same source prototype makes each compiler select the platform ABI. */
extern CGRect CGRegionGetBoundingBox(const void *region);
static CGRect region_bounds(const void *region) {
    return CGRegionGetBoundingBox(region);
}
extern void *CGRegionCreateWithRect(CGRect rect);
extern void CGRegionRelease(void *region);
extern CGRect CA_CGRectApplyTransform(CGRect rect, CATransform3D transform);

struct test_state {
    unsigned failures;
    unsigned iterations;
};

static const CGRect region_cases[] = {
    { { 0.0, 0.0 }, { 1.0, 1.0 } },
    { { -23.0, 47.0 }, { 631.0, 277.0 } },
    { { -40000.0, -30000.0 }, { 80000.0, 60000.0 } },
    { { 3.0, -18.0 }, { 199.0, 75.0 } },
};

static const CGRect transform_cases[] = {
    { { -23.5, 47.25 }, { 631.5, 277.25 } },
    { { 3.125, -18.75 }, { 199.5, 75.25 } },
    { { -100000.0, 250000.0 }, { 800000.0, 600000.0 } },
};
static volatile int null_reported;

static int near_value(double a, double b) {
    if (a == b) return 1;
    if (!(a < 1.0e300 && a > -1.0e300 && b < 1.0e300 && b > -1.0e300)) return 0;
    double scale = 1.0 + (a < 0.0 ? -a : a) + (b < 0.0 ? -b : b);
    double delta = a - b;
    if (delta < 0.0) delta = -delta;
    return delta <= 2.0e-10 * scale;
}

static int same_rect(CGRect a, CGRect b) {
    return near_value(a.origin.x, b.origin.x) &&
           near_value(a.origin.y, b.origin.y) &&
           near_value(a.size.width, b.size.width) &&
           near_value(a.size.height, b.size.height);
}

static CGRect transformed_bounds(CGRect r, CATransform3D t) {
    double x[4] = { r.origin.x, r.origin.x + r.size.width,
                    r.origin.x, r.origin.x + r.size.width };
    double y[4] = { r.origin.y, r.origin.y,
                    r.origin.y + r.size.height, r.origin.y + r.size.height };
    double xmin = 0.0, xmax = 0.0, ymin = 0.0, ymax = 0.0;
    for (unsigned i = 0; i < 4; i++) {
        double w = x[i] * t.m14 + y[i] * t.m24 + t.m44;
        double tx = (x[i] * t.m11 + y[i] * t.m21 + t.m41) / w;
        double ty = (x[i] * t.m12 + y[i] * t.m22 + t.m42) / w;
        if (i == 0) { xmin = xmax = tx; ymin = ymax = ty; }
        else {
            if (tx < xmin) xmin = tx;
            if (tx > xmax) xmax = tx;
            if (ty < ymin) ymin = ty;
            if (ty > ymax) ymax = ty;
        }
    }
    return CGRectMake(xmin, ymin, xmax - xmin, ymax - ymin);
}

static unsigned check_region_round(void) {
    unsigned failures = 0;
    CGRect null_bounds = region_bounds(NULL);
    if (getenv("REGION_ABI_REPORT_NULL") &&
        __sync_bool_compare_and_swap(&null_reported, 0, 1))
        printf("NULL region bounds: x=%.17g y=%.17g w=%.17g h=%.17g\n",
               null_bounds.origin.x, null_bounds.origin.y,
               null_bounds.size.width, null_bounds.size.height);
    if (!same_rect(null_bounds, CGRectNull)) failures++;

    for (size_t i = 0; i < sizeof(region_cases) / sizeof(region_cases[0]); i++) {
        CGRect r = region_cases[i];
        CGPathRef path = CGPathCreateWithRect(r, NULL);
        if (!path) { failures++; continue; }
        CGRect path_bounds = CGPathGetBoundingBox(path);
        CGPathRelease(path);
        if (!same_rect(path_bounds, r)) failures++;

        void *region = CGRegionCreateWithRect(r);
        if (!region) { failures++; continue; }
        CGRect actual = region_bounds(region);
        CGRegionRelease(region);
        if (!same_rect(actual, r)) failures++;
    }
    return failures;
}

static unsigned check_transform_round(void) {
    unsigned failures = 0;
    CATransform3D transforms[4];
    transforms[0] = CATransform3DIdentity;

    transforms[1] = CATransform3DIdentity;
    transforms[1].m11 = 2.0;
    transforms[1].m22 = 3.0;
    transforms[1].m41 = 7.0;
    transforms[1].m42 = -11.0;

    transforms[2] = CATransform3DIdentity;
    transforms[2].m11 = 0.6;
    transforms[2].m12 = 0.8;
    transforms[2].m21 = -0.8;
    transforms[2].m22 = 0.6;
    transforms[2].m41 = 13.0;
    transforms[2].m42 = -7.0;

    transforms[3] = CATransform3DIdentity;
    transforms[3].m11 = 1.1;
    transforms[3].m12 = 0.15;
    transforms[3].m21 = -0.2;
    transforms[3].m22 = 0.9;
    transforms[3].m41 = -5.0;
    transforms[3].m42 = 12.0;
    transforms[3].m14 = 1.0e-7;
    transforms[3].m24 = -5.0e-8;

    for (size_t i = 0; i < sizeof(transform_cases) / sizeof(transform_cases[0]); i++) {
        for (size_t j = 0; j < sizeof(transforms) / sizeof(transforms[0]); j++) {
            CGRect expected = transformed_bounds(transform_cases[i], transforms[j]);
            CGRect actual = CA_CGRectApplyTransform(transform_cases[i], transforms[j]);
            if (!same_rect(actual, expected)) failures++;
        }
    }
    return failures;
}

static void *worker(void *opaque) {
    struct test_state *state = (struct test_state *)opaque;
    for (unsigned i = 0; i < state->iterations; i++)
        state->failures += check_region_round() + check_transform_round();
    return NULL;
}

int main(int argc, char **argv) {
    unsigned iterations = 1;
    unsigned workers = 1;
    if (argc == 3) {
        iterations = (unsigned)strtoul(argv[1], NULL, 10);
        workers = (unsigned)strtoul(argv[2], NULL, 10);
    } else if (argc != 1 || !iterations || !workers) {
        fprintf(stderr, "usage: region_abi [iterations-per-thread thread-count]\n");
        return 2;
    }
    if (iterations == 0 || workers == 0 || workers > 16 || iterations > 100000) {
        fprintf(stderr, "invalid test dimensions\n");
        return 2;
    }

    pthread_t threads[16];
    struct test_state state[16];
    for (unsigned i = 0; i < workers; i++) {
        state[i].failures = 0;
        state[i].iterations = iterations;
        int error = pthread_create(&threads[i], NULL, worker, &state[i]);
        if (error != 0) {
            fprintf(stderr, "pthread_create failed: %d\n", error);
            return 3;
        }
    }
    unsigned failures = 0;
    for (unsigned i = 0; i < workers; i++) {
        int error = pthread_join(threads[i], NULL);
        if (error != 0) {
            fprintf(stderr, "pthread_join failed: %d\n", error);
            return 3;
        }
        failures += state[i].failures;
    }
    if (failures) {
        fprintf(stderr, "FAIL: %u mismatches across %u threads x %u rounds\n",
                failures, workers, iterations);
        return 1;
    }
    printf("PASS: CGRegionGetBoundingBox, CGPathGetBoundingBox control, and "
           "CA_CGRectApplyTransform across %u threads x %u rounds\n",
           workers, iterations);
    return 0;
}
