/*
 *  HelenOS-specific platform abstractions for Mbed TLS
 *
 *  helenos_config.h defines MBEDTLS_PLATFORM_GMTIME_R_ALT and
 *  MBEDTLS_PLATFORM_MS_TIME_ALT, so these functions must be provided
 *  here, inside the library itself, instead of by the application.
 */

#include <errno.h>
#include <time.h>

#include <mbedtls/platform_time.h>
#include <mbedtls/platform_util.h>

/** Broken-down time for verification of certificates. */
struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *tt,
                                     struct tm *tm)
{
	return time_utc2tm(*tt, tm) == EOK ? tm : NULL;
}

/** Milliseconds from start of the system. */
mbedtls_ms_time_t mbedtls_ms_time(void)
{
	struct timespec ts;

	getuptime(&ts);
	return (mbedtls_ms_time_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
