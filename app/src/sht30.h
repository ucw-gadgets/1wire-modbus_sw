#ifndef SHT30_H
#define SHT30_H

#include <stdint.h>

struct sht30_result {
    uint32_t timestamp;
    int16_t temperature_centi;
    uint16_t humidity_centi;
};

extern struct sht30_result sht30_result;

int sht30_fetch(void);

#endif // SHT30_H
