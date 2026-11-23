#pragma once

#include "board.h"

class BoardI2cGuard {
public:
    BoardI2cGuard() noexcept { board_i2c_lock(); }
    ~BoardI2cGuard() { board_i2c_unlock(); }

    BoardI2cGuard(const BoardI2cGuard &) = delete;
    BoardI2cGuard &operator=(const BoardI2cGuard &) = delete;
};
