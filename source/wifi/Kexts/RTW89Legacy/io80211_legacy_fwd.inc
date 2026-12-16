/*
 * io80211_legacy_fwd.inc
 * RTW89 for macOS
 *
 * Forward declarations for the reconstructed IO80211FamilyLegacy classes.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef _RTW89_IO80211_LEGACY_FWD
#define _RTW89_IO80211_LEGACY_FWD

class IO80211Controller;
class IO80211Interface;
class IO80211VirtualInterface;
class IO80211P2PInterface;
class IO80211SkywalkInterface;
class IO80211PeerManager;

struct IO80211FlowQueue;
struct __mbuf;
struct __ifnet;
struct ifnet_init_eparams;
struct apple80211_debug_command;
struct CCPipe;
struct FlowIdMetadata;
struct packet_info_tag;
class  IOSkywalkInterface;

enum IOMbufServiceClass : unsigned int;

enum IO80211CountryCodeOp : unsigned int;
enum IO80211FeatureCode    : unsigned int;
enum IO80211LinkState      : unsigned int;

#endif
