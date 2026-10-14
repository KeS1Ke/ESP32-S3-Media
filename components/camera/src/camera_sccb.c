/* esp32-camera SCCB transactions participate in the board's shared I2C lock.
   Linker wrappers keep the managed dependency unmodified. No sensor reset or
   register-table delay is held under the lock. Signatures follow sccb.h. */
#include "board.h"

#define WRAP(ret, name, params, args) \
    ret __real_##name params; \
    ret __wrap_##name params { \
        board_i2c_lock(); \
        ret result = __real_##name args; \
        board_i2c_unlock(); \
        return result; \
    }

WRAP(int, SCCB_Probe, (uint8_t addr), (addr))
WRAP(uint8_t, SCCB_Read, (uint8_t addr, uint8_t reg), (addr, reg))
WRAP(int, SCCB_Write, (uint8_t addr, uint8_t reg, uint8_t val), (addr, reg, val))
WRAP(uint8_t, SCCB_Read16, (uint8_t addr, uint16_t reg), (addr, reg))
WRAP(int, SCCB_Write16, (uint8_t addr, uint16_t reg, uint8_t val), (addr, reg, val))
WRAP(uint16_t, SCCB_Read_Addr16_Val16, (uint8_t addr, uint16_t reg), (addr, reg))
WRAP(int, SCCB_Write_Addr16_Val16, (uint8_t addr, uint16_t reg, uint16_t val), (addr, reg, val))
