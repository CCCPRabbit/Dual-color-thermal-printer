/**
  * comm.h - serial protocol handler (USART1 + DMA, see protocol.h)
  */
#ifndef COMM_H
#define COMM_H

#include "main.h"

void Comm_Init(void);
void Comm_Poll(void);     /* call continuously from the main loop */

#endif /* COMM_H */
