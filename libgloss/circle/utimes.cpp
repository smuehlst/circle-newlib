/*
 * File times: conversion between FAT and Unix time, utimes() and
 * utimensat().
 */

#include "config.h"

#include "wrap_fatfs.h"
#include "filetime.h"

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <time.h>

#include "circle_macros.h"
#include <circle/timer.h>

namespace
{
    // Difference of the local time to UTC in seconds
    long TimeZoneSeconds (void)
    {
        CTimer * const timer = CTimer::Get ();
        return timer ? static_cast<long> (timer->GetTimeZone ()) * 60 : 0;
    }

    // Days since 1970-01-01 for a date of the proleptic Gregorian calendar
    long long DaysFromCivil (int y, unsigned m, unsigned d)
    {
        y -= m <= 2;
        long long const era = (y >= 0 ? y : y - 399) / 400;
        unsigned const yoe = static_cast<unsigned> (y - era * 400);
        unsigned const doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
        unsigned const doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + static_cast<long long> (doe) - 719468;
    }

    // Date for days since 1970-01-01
    void CivilFromDays (long long z, int * const py, unsigned * const pm,
                        unsigned * const pd)
    {
        z += 719468;
        long long const era = (z >= 0 ? z : z - 146096) / 146097;
        unsigned const doe = static_cast<unsigned> (z - era * 146097);
        unsigned const yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        unsigned const doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        unsigned const mp = (5 * doy + 2) / 153;
        *pd = doy - (153 * mp + 2) / 5 + 1;
        *pm = mp < 10 ? mp + 3 : mp - 9;
        *py = static_cast<int> (static_cast<long long> (yoe) + era * 400) + (*pm <= 2);
    }

    // FatFs result to errno, as in stat()
    int ErrnoFromFResult (FRESULT fr)
    {
        switch (fr)
        {
        case FR_NO_FILE:
        case FR_NO_PATH:
        case FR_INVALID_NAME:
        case FR_INVALID_DRIVE:
            return ENOENT;

        case FR_WRITE_PROTECTED:
            return EROFS;

        case FR_DENIED:
            return EACCES;

        default:
            return EIO;
        }
    }

    bool IsValidUsec (suseconds_t usec)
    {
        return usec >= 0 && usec < 1000000;
    }

    bool IsValidTimespecNsec (long nsec)
    {
        return nsec == UTIME_NOW || nsec == UTIME_OMIT
               || (nsec >= 0 && nsec < 1000000000L);
    }

    // Set the modification time of a file or directory
    int SetModificationTime (char const * const path, time_t t)
    {
        if (!path || *path == '\0')
        {
            errno = ENOENT;
            return -1;
        }

        FILINFO finfo;
        memset (&finfo, 0, sizeof finfo);
        if (!_CircleStdlib::UnixToFatTime (t, &finfo.fdate, &finfo.ftime))
        {
            errno = EINVAL;
            return -1;
        }

        FRESULT const fr = f_utime (path, &finfo);
        if (fr != FR_OK)
        {
            errno = ErrnoFromFResult (fr);
            return -1;
        }

        return 0;
    }
}

namespace _CircleStdlib
{
    time_t FatTimeToUnix (WORD fdate, WORD ftime)
    {
        unsigned const month = (fdate >> 5) & 0x0F;
        unsigned const day = fdate & 0x1F;
        if (month < 1 || month > 12 || day < 1)
        {
            return 0;
        }

        int const year = 1980 + (fdate >> 9);
        long long const local = DaysFromCivil (year, month, day) * 86400LL
                                + (ftime >> 11) * 3600LL
                                + ((ftime >> 5) & 0x3F) * 60LL
                                + (ftime & 0x1F) * 2LL;

        long long const unix_time = local - TimeZoneSeconds ();
        long long const max_time =
            static_cast<long long> ((1ULL << (sizeof (time_t) * CHAR_BIT - 1)) - 1);
        if (unix_time > max_time)
        {
            return static_cast<time_t> (max_time);
        }

        return static_cast<time_t> (unix_time);
    }

    bool UnixToFatTime (time_t t, WORD * const pfdate, WORD * const pftime)
    {
        // FAT local time range: 1980-01-01 00:00:00 to 2107-12-31 23:59:59
        long long const FatMinLocal = DaysFromCivil (1980, 1, 1) * 86400LL;
        long long const FatMaxLocal = DaysFromCivil (2108, 1, 1) * 86400LL - 1;

        long long const tz = TimeZoneSeconds ();
        long long const t_ll = static_cast<long long> (t);
        if (t_ll < FatMinLocal - tz || t_ll > FatMaxLocal - tz)
        {
            return false;
        }

        long long const local = t_ll + tz;
        long long const days = local / 86400;
        long long const secs = local % 86400;

        int year;
        unsigned month, day;
        CivilFromDays (days, &year, &month, &day);

        *pfdate = static_cast<WORD> (((year - 1980) << 9) | (month << 5) | day);
        *pftime = static_cast<WORD> (((secs / 3600) << 11)
                                     | (((secs / 60) % 60) << 5)
                                     | ((secs % 60) / 2));
        return true;
    }
}

extern "C"
{
    // FAT keeps only the modification time, so the access time is ignored.

    int utimes (char const * const filename, struct timeval const times[2])
    {
        if (times && (!IsValidUsec (times[0].tv_usec)
                      || !IsValidUsec (times[1].tv_usec)))
        {
            errno = EINVAL;
            return -1;
        }

        time_t const t = times ? times[1].tv_sec : time (nullptr);
        return SetModificationTime (filename, t);
    }

    int utimensat (int dirfd, char const * const pathname,
                   struct timespec const times[2], int flags)
    {
        if ((flags & ~AT_SYMLINK_NOFOLLOW) != 0)
        {
            errno = EINVAL;
            return -1;
        }

        if (dirfd != AT_FDCWD)
        {
            errno = ENOTSUP;
            return -1;
        }

        if (times && (!IsValidTimespecNsec (times[0].tv_nsec)
                      || !IsValidTimespecNsec (times[1].tv_nsec)))
        {
            errno = EINVAL;
            return -1;
        }

        time_t t;
        if (!times || times[1].tv_nsec == UTIME_NOW)
        {
            t = time (nullptr);
        }
        else if (times[1].tv_nsec == UTIME_OMIT)
        {
            // Nothing to change, but the file must exist
            FRESULT const fr = pathname && *pathname ? f_stat (pathname, nullptr)
                                                     : FR_NO_FILE;
            if (fr != FR_OK)
            {
                errno = ErrnoFromFResult (fr);
                return -1;
            }
            return 0;
        }
        else
        {
            t = times[1].tv_sec;
        }

        return SetModificationTime (pathname, t);
    }
}
