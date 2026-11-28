// SPDX-License-Identifier: GPL-3.0-only
//
// Linux-only device recovery export.

#pragma once

#include "iPhoneMirror/CoreApi.h"

// Resets the iPhone's USB port, which the device sees much like a replug. It is
// the way out of a QuickTime session left half open by an interrupted run: the
// device then ignores stop requests and sends no picture to new sessions. Fails
// with SessionAlreadyExists while a capture session is running.
IM_API std::int32_t IM_CALL im_linux_reset_device(const wchar_t* serial);
