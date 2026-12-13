#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0

from packaging.version import parse as Version

version = "2.0.4"
# Oldest server version the client still works with. The newer server features (port VID, write queue)
# are reported by the server and used only when present, so an older server keeps the former flow.
min_compatible_version = "2.0.3"
# latest_url = "https://aiot.realmcu.com/en/latest/tools/vscode/index.html#advanced-features"
latest_url = f"https://aiot.realmcu.com/download/misc/AmebaRemoteService_v{version}.exe"

def isVersionLatest(remote_version, local_version) -> bool:
    if Version(remote_version) < Version(local_version):
        print(f" {remote_version} < {local_version} !")
        return False
    return True
