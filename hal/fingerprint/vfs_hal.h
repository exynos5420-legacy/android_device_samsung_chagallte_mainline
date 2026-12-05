/*
 * SPDX-FileCopyrightText: 2016 The CyanogenMod Project
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Contract between the trustlet engine (vfs_tz.c) and the AIDL service
 * (Engine.cpp). The engine's workers report through these functions; the
 * opaque "vdev" pointer is the Engine.
 */

#ifndef VFS_HAL_H_
#define VFS_HAL_H_

#include <stdbool.h>
#include <stdint.h>

#include "vfs61xx_ioctl.h"
#include "vfs_common.h"

#define SENSOR_FILE_NAME "/dev/vfsspi"

#ifdef __cplusplus
extern "C" {
#endif

/* Sensor (/dev/vfsspi), shared with the engine. */
extern vcs_sensor_t sensor;
int sensor_init();
int sensor_uninit();
int sensor_capture_start();

/* Templates of the active group. */
int db_write_to_db(void* vdev, bool remove, int fid);
int db_snapshot_templates(void* vdev, template_snapshot_t* snap, uint8_t* buf, uint32_t buf_len);
bool db_snapshot_current(void* vdev, const template_snapshot_t* snap, int index);

/* Results, in legacy fingerprint error / acquired-info numbering. */
void send_error_notice(void* vdev, int error);
void send_acquired_notice(void* vdev, int acquired_ret);
void send_acquired_info(void* vdev, int acquired_info);
void send_enroll_notice(void* vdev, int fid, int remaining);
void send_authenticated_notice(void* vdev, int fid);
void send_rejected_notice(void* vdev);

#ifdef __cplusplus
}
#endif

#endif /* VFS_HAL_H_ */
