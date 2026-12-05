/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 *
 * Headless message boxes: write to stderr instead of opening a dialog.
 *
 */

#include <cstdio>
#include <span>
#include "messagebox.h"

namespace dcx {

void msgbox_warning(const std::span<const char> message)
{
	fprintf(stderr, "warning: %.*s\n", static_cast<int>(message.size()), message.data());
}

void msgbox_error(const char *const message)
{
	fprintf(stderr, "%s\n", message);
}

}
