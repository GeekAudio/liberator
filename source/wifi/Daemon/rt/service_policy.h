/*
 * service_policy.h
 * RTW89 for macOS
 *
 * Service lifecycle policy for the rtw89d daemon.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW_SERVICE_POLICY_H
#define RTW_SERVICE_POLICY_H

#define RTW_R5_BUILD_ID "RTW89_R6_INTERNET_V1"

static int rtw_service_exit(int scan_rc,int join_rc,int stop,int auth_status,
    int key_cleanup,int route_owned,int route_cleanup)
{
    if (key_cleanup || (route_owned && route_cleanup)) return 1;
    if (stop && (!join_rc || join_rc==-125)) return 0;
    if (scan_rc) return 1;
    if (auth_status==37 && join_rc) return 75;
    switch(join_rc) {
    case -11: case -67: case -99: case -110: case -113: case -116: return 75;
    default: return 1;
    }
}

static int rtw_service_exit_r6(int scan_rc,int join_rc,int stop,int auth_status,int deauth_rx,
    int key_cleanup,int route_owned,int route_cleanup)
{
    int code=rtw_service_exit(scan_rc,join_rc,stop,auth_status,key_cleanup,route_owned,route_cleanup);
    if (code==1 && !scan_rc && !stop && !key_cleanup && !(route_owned && route_cleanup) &&
        join_rc==-111 && auth_status==0 && deauth_rx>0) return 75;
    return code;
}
#endif
