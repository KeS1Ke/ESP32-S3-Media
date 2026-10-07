/* I2C handle types only: the simulator has no bus, but board.h and media.h
   mention these handles in their signatures. */
#pragma once

typedef struct i2c_master_bus_t *i2c_master_bus_handle_t;
typedef struct i2c_master_dev_t *i2c_master_dev_handle_t;
