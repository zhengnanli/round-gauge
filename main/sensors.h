#pragma once
#include <stdbool.h>
#include "driver/i2c_master.h"

// The board's accelerometer (QMI8658), real-time clock (PCF85063) and PWR button (behind a TCA9554).
void sensors_init(i2c_master_bus_handle_t bus);
bool sensors_read_g(float *right, float *forward); // acceleration of the car, in g
void sensors_read_felt(float *right, float *up);   // the same reading with gravity, in the axes of the turned picture
void sensors_set_rotation(int quarters_clockwise); // how the picture is turned on the board
int sensors_up_side(void);                         // the quarter turns that put it upright, -1: not known
void sensors_zero_g(void);                         // take the next reading as standstill
bool sensors_read_clock(int *hour, int *minute, int *second); // false when not set
bool sensors_pwr_button(void); // true while pressed
void sensors_set_clock(int hour, int minute, int second);
bool sensors_read_date(int *year, int *month, int *day); // false when not set
void sensors_set_date(int year, int month, int day);
