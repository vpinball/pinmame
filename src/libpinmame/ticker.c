// license:BSD-3-Clause

#if !defined(_WIN32) && !defined(_WIN64)

#include "driver.h"
#include <time.h>

/* The clock the throttle, the speed shown and the profiler go by: CLOCK_MONOTONIC, in microseconds. Not the time of
   day (gettimeofday), which jumps when the clock is set: by NTP, or on a Raspberry Pi, which has no clock of its own,
   when the network gives it the date after it booted (a throttle would then stall, or race to catch up) */
static cycles_t monotonic_us(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (cycles_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

inline cycles_t osd_cycles(void) {
	return monotonic_us();
}

inline cycles_t osd_cycles_per_second(void) {
	return 1000000;
}

inline cycles_t osd_profiling_ticks(void) {
	return monotonic_us();
}

#endif
