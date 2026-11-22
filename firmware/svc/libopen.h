/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
#ifndef LIBOPEN_H
#define LIBOPEN_H

/* 0: the index is open and its views are ready; -1 no index file, -2 no index in it or a
 * damaged one, -3 the views could not be set up */
int svc_library_open(void);

#endif
