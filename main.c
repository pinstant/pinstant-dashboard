// SPDX-License-Identifier: GPL-2.0-or-later
#include "pindash.h"

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    return pin_dashboard_run(0);
}
