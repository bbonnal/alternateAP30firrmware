/* FatFs configuration of the AP30 firmware (ADR 0005): read-write, FAT12/16/32 and exFAT,
 * long names in UTF-8, volume 0 = internal memory, volume 1 = microSD card.
 * The file keeps FatFs's own layout and comments (BSD-style licence, ChaN). */
/*
 * ffconf.h — FatFs R0.16 configuration for FieldLink (see fl/fs.h, ADR 0013).
 *
 * Owned by the framework, not by a board: the eMMC, an SD card and the
 * simulator's disk images all run the same FatFs build. Everything FatFs is
 * reached through fl_fs_*(), which adds volume locking, path rules and the
 * atomic file replacement.
 *
 * The options that matter:
 *   - LFN with UTF-8 API: protocol paths are UTF-8 strings, and long names
 *     keep files written by a PC readable on the device and back.
 *   - LFN working buffer on the stack (FF_USE_LFN 2): thread-safe with several
 *     volumes. Every task that calls fl_fs_*() needs about 1 KB of stack for it.
 *   - Reentrant (per-volume mutex) + file lock table: several tasks may use
 *     the filesystem, and a file open for writing cannot be opened twice.
 *   - FSINFO free count not trusted: after a power cut it may be stale, so the
 *     first free-space query of a mount scans the FAT (about 0.1 s on 512 MB).
 *   - No exFAT (patent licensing for non-Linux firmware; cards > 32 GB must be
 *     formatted FAT32), no relative paths, 512-byte sectors only.
 */
#define FFCONF_DEF 80386 /* Revision ID (must match ff.h) */

/*---------------------------------------------------------------------------/
/ Function configuration
/---------------------------------------------------------------------------*/
#define FF_FS_READONLY 0
#define FF_FS_MINIMIZE 0
#define FF_USE_FIND 0
#ifndef FF_USE_MKFS
#define FF_USE_MKFS 0
#endif
#define FF_USE_FASTSEEK 0
#ifndef FF_USE_EXPAND
#define FF_USE_EXPAND 1
#endif
#define FF_USE_CHMOD 0
#define FF_USE_LABEL 0
#define FF_USE_FORWARD 0
#define FF_USE_STRFUNC 0
#define FF_PRINT_LLI 0
#define FF_PRINT_FLOAT 0
#define FF_STRF_ENCODE 0

/*---------------------------------------------------------------------------/
/ Locale and namespace configuration
/---------------------------------------------------------------------------*/
#define FF_CODE_PAGE 437
#define FF_USE_LFN 1
#define FF_MAX_LFN 255
#define FF_LFN_UNICODE 2  /* the API speaks UTF-8 */
#define FF_LFN_BUF 255
#define FF_SFN_BUF 12
#define FF_FS_RPATH 0
#define FF_PATH_DEPTH 10

/*---------------------------------------------------------------------------/
/ Drive/Volume configuration
/---------------------------------------------------------------------------*/
#define FF_VOLUMES 2
#define FF_STR_VOLUME_ID 0
#define FF_VOLUME_STRS "RAM", "NAND", "CF", "SD", "SD2", "USB", "USB2", "USB3"
#define FF_MULTI_PARTITION 0 /* a volume is a whole block device, or a window of it (fl_fs) */
#define FF_MIN_SS 512
#define FF_MAX_SS 512
#define FF_LBA64 0
#define FF_MIN_GPT 0x10000000
#define FF_USE_TRIM 0

/*---------------------------------------------------------------------------/
/ System configuration
/---------------------------------------------------------------------------*/
#define FF_FS_TINY 0
#define FF_FS_EXFAT 1
#define FF_FS_NORTC 1
#define FF_NORTC_MON 11
#define FF_NORTC_MDAY 20
#define FF_NORTC_YEAR 2026
#define FF_FS_CRTIME 0
#define FF_FS_NOFSINFO 1
#define FF_FS_LOCK 0
#define FF_FS_REENTRANT 0
#define FF_FS_TIMEOUT 1000
