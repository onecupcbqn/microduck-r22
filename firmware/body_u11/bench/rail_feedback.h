#ifndef R22_RAIL_FEEDBACK_H
#define R22_RAIL_FEEDBACK_H

#include "board.h"

void rail_feedback_init(void);
void rail_feedback_sample(const board_adc *sample);

#endif
