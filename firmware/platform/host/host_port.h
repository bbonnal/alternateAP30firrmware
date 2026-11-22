/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#ifndef HOST_PORT_H
#define HOST_PORT_H

int host_open_image(int vol, const char *path, int writable);  /* 0: internal, 1: card */
extern int host_log_quiet;

#endif
