#pragma once

#include <CoreS3Board.h>
#include <helpers/KissModemRadio.h>
#include <helpers/AutoDiscoverRTCClock.h>
#include <helpers/SensorManager.h>
#include <helpers/sensors/EnvironmentSensorManager.h>
#ifdef DISPLAY_CLASS
  #include "CoreS3Display.h"
  #include <UITask.h>   // needs -I(nclude) path setting
#endif

extern CoreS3Board board;
extern KissModemRadio radio_driver;
extern AutoDiscoverRTCClock rtc_clock;
extern EnvironmentSensorManager sensors;

#ifdef DISPLAY_CLASS
  extern DISPLAY_CLASS display;
  extern UITask ui_task;
#endif

bool radio_init();
mesh::LocalIdentity radio_new_identity();
