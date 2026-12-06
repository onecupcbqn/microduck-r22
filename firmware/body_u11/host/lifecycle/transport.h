#pragma once
#include <stddef.h>
#include <stdint.h>
#include <termios.h>
struct bus { int fd,oe; struct termios previous; };
int bus_open(struct bus *);
void bus_close(struct bus *);
int bus_transfer(struct bus *, const uint8_t *wire, size_t bytes,
                 uint8_t *received, size_t capacity, unsigned reservation_us);
int64_t clock_us(void);
void delay_us(unsigned us);
