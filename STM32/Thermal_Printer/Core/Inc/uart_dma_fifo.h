/*
 * uart_dma_fifo.h
 *
 *  Created on: 2026. 11. 30.
 *      Author: KMS-PC
 */

#ifndef INC_UART_DMA_FIFO_H_
#define INC_UART_DMA_FIFO_H_

HAL_StatusTypeDef uart_rx_init(UART_HandleTypeDef *huart);
uint16_t uart_rx_available(UART_HandleTypeDef *huart);
uint8_t uart_getchar(UART_HandleTypeDef *huart);
void uart_rx_error_check(UART_HandleTypeDef *huart);

#endif /* INC_UART_DMA_FIFO_H_ */
