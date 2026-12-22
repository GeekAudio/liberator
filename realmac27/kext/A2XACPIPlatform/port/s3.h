// SPDX-License-Identifier: BSD-3-Clause
// s3.h - ACPI S3 sleep for the platform expert (s3.cpp).
#pragma once
void A2XS3Start(void);          // after the namespace is loaded; registers the sleep notices (off until sysctl)
bool A2XS3SleepBootCPU(void);   // boot CPU haltCPU: true when it entered S3 and has resumed
