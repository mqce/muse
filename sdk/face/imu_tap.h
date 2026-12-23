#pragma once

#include <stdbool.h>
#include <stdint.h>

bool imu_tap_begin();
bool imu_tap_ready();
bool imu_tap_take_double();
void imu_tap_cancel();
