/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* A first screen, shared by the device demo and the simulator, to prove the port */
#ifndef UI_DEMO_H
#define UI_DEMO_H

void ui_demo_create(void);
void ui_demo_wheel(int delta);
extern int ui_demo_focus_changes, ui_demo_clicks, ui_demo_volume;

#endif
