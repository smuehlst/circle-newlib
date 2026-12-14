#ifndef _CIRCNEWLIB_FILETIME_H
#define _CIRCNEWLIB_FILETIME_H

#include <sys/types.h>
#include "wrap_fatfs.h"

namespace _CircleStdlib
{
    /*
     * FAT stores the local time (Circle's FatFs writes CTimer's local
     * time), with a resolution of 2 seconds, from 1980 to 2107.
     */

    // FAT date and time to seconds since 1970 (UTC), 0 if not set
    time_t FatTimeToUnix (WORD fdate, WORD ftime);

    // Seconds since 1970 (UTC) to FAT date and time, false if out of range
    bool UnixToFatTime (time_t t, WORD *pfdate, WORD *pftime);
}

#endif
