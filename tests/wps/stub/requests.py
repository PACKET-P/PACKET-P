# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# A stand-in for the requests package, for WPS under test (tests/wps_capture.py, tests/wps_bpq.py): WPS imports it for
# push notifications and the BPQ queue monitor, both off in tests/wps/env.json, so nothing calls it.
def _off(*a, **k):
    raise RuntimeError("requests is not available under test")


get = post = put = delete = _off
