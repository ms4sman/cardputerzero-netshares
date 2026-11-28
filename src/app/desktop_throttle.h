/*
 * SPDX-License-Identifier: MIT
 *
 * Desktop-only test helper: wraps a RemoteFs so file reads and writes run no
 * faster than NETSHARES_TEST_THROTTLE_KBPS kilobytes per second. A local test
 * server is far faster than the CardputerZero's Wi-Fi, which makes the
 * progress panel impossible to see (and store screenshots unrealistic).
 */

#pragma once

#if USE_DESKTOP

#include "remote_fs.h"

#include <memory>

namespace app {

// Returns `fs` unchanged unless NETSHARES_TEST_THROTTLE_KBPS is set.
std::unique_ptr<remote::RemoteFs> maybe_throttle(std::unique_ptr<remote::RemoteFs> fs);

} // namespace app

#endif
