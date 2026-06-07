/*---------------------------------------------------------------------------/
/  FatFs - Generic FAT Filesystem module  R0.15b configuration file
/  For SensiNerveX v2.0 – STM32F405, 1 SPI SD drive, no Unicode, no LFN
/----------------------------------------------------------------------------/
/ This is the FatFs configuration file. It is used to configure the FatFs
/ module. Modify here according to your requirements.
/---------------------------------------------------------------------------*/

#ifndef FFCONF_DEF
#define FFCONF_DEF 5385    /* Revision ID */

/*---------------------------------------------------------------------------/
/ Function Configurations
/---------------------------------------------------------------------------*/

#define FF_FS_READONLY  0   /* 0=R/W, 1=Read only */
#define FF_FS_MINIMIZE  0   /* 0=Full features */

/* f_find and f_findfirst enabled */
#define FF_USE_FIND     0
/* f_mkfs enabled */
#define FF_USE_MKFS     1
/* f_fastseek enabled */
#define FF_USE_FASTSEEK 0
/* f_expand enabled */
#define FF_USE_EXPAND   0
/* f_chmod, f_utime enabled */
#define FF_USE_CHMOD    0
/* f_label enabled */
#define FF_USE_LABEL    0
/* f_forward enabled */
#define FF_USE_FORWARD  0
/* f_strf* enabled */
#define FF_USE_STRFUNC  0
/* f_gets max line length */
#define FF_PRINT_LLI    0
#define FF_PRINT_FLOAT  0
#define FF_STRF_ENCODE  0

/*---------------------------------------------------------------------------/
/ Locale and Namespace Configurations
/---------------------------------------------------------------------------*/

/* Code page – 437 = US ASCII (simplest, smallest) */
#define FF_CODE_PAGE    437

/* Long File Name support – disabled (saves ~8 KB flash) */
#define FF_USE_LFN      0
#define FF_MAX_LFN      255
#define FF_LFN_UNICODE  0
#define FF_LFN_BUF      255
#define FF_SFN_BUF      12

/* Relative path support disabled */
#define FF_FS_RPATH     0

/* File system path string encoding */
#define FF_STR_VOLUME_ID    0
#define FF_VOLUME_STRS      "SD"

/* Number of volumes (drives) */
#define FF_VOLUMES          1
/* Multi-partition support */
#define FF_MULTI_PARTITION  0

/* Minimum sector size (512 bytes for SD cards) */
#define FF_MIN_SS           512
#define FF_MAX_SS           512

/* exFAT support disabled (saves flash) */
#define FF_FS_EXFAT         0
/* 64-bit LBA/GPT/TRIM disabled for small FAT32 SD cards */
#define FF_LBA64            0
#define FF_MIN_GPT          0x10000000
#define FF_USE_TRIM         0

/* FS disk I/O trust – 0 = always verify */
#define FF_FS_NOFSINFO      0

/*---------------------------------------------------------------------------/
/ Drive/Volume Configurations
/---------------------------------------------------------------------------*/

/* Timeout for disk functions (in timer ticks = ms) */
#define FF_FS_TIMEOUT   1000

/* Sync object type – not used (single-thread) */
#define FF_SYNC_t       void*

/*---------------------------------------------------------------------------/
/ System Configurations
/---------------------------------------------------------------------------*/

/* re-entrant: 0 = not (single thread bare metal) */
#define FF_FS_REENTRANT 0
#define FF_FS_LOCK      0

/* Tiny buffer (saves RAM at cost of speed) – 0=normal */
#define FF_FS_TINY      0

/* ExFAT nesting support */
#define FF_FS_NORTC     1   /* 1 = no RTC (use 0 for timestamp) */
#define FF_FS_CRTIME    0
#define FF_NORTC_MON    1
#define FF_NORTC_MDAY   1
#define FF_NORTC_YEAR   2025

#endif /* FFCONF_DEF */
