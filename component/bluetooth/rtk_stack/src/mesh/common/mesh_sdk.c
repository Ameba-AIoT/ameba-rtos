/*
 * Copyright (c) 2026, Realtek Semiconductor Corporation
 *
 * SPDX-License-Identifier: LicenseRef-Realtek-5-Clause
 */

#include "mesh_api.h"
#include "mesh_sdk.h"
#include "version.h"

int mesh_sdk_version(void)
{
    DBG_DIRECT("Mesh SDK Ver: %s, GCID: 0x%x, Build Time: %s", VERSION_BUILD_STR,
               VERSION_GCID, BUILDING_TIME);
    return 0;
}
