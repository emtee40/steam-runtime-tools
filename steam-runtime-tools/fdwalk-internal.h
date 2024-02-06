/*<private_header>*/
/*
 * Copyright © 2024 Collabora Ltd.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

int _srt_closefrom (int lowfd);
int _srt_fdwalk_set_cloexec (int lowfd);
