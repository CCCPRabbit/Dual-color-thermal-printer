/*
 * uart_dma_fifo.c
 *
 *  Created on: 2026. 11. 30.
 *      Author: KMS-PC
 */
#include "main.h"

/* Must be a power of 2 (uart_rx_available() relies on it) and hold everything that arrives
 * while the main loop is busy: one PRINT_DATA frame is up to 777 bytes, and one print step
 * can block for more than 20 ms (921600 baud = 92 bytes per ms). */
#define UART_RX_BUFFER_SIZE	2048

uint8_t uart_rx_buffer[UART_RX_BUFFER_SIZE]={0,};
uint16_t uart_rx_index=0;

HAL_StatusTypeDef uart_rx_init(UART_HandleTypeDef *huart)
{
	return HAL_UART_Receive_DMA(huart,uart_rx_buffer,UART_RX_BUFFER_SIZE);
}

uint16_t uart_rx_available(UART_HandleTypeDef *huart)
{
	return (UART_RX_BUFFER_SIZE-__HAL_DMA_GET_COUNTER(huart->hdmarx)-uart_rx_index)%UART_RX_BUFFER_SIZE;
}

uint8_t uart_getchar(UART_HandleTypeDef *huart)
{
	uint8_t rx_byte;
	rx_byte=uart_rx_buffer[uart_rx_index];
	uart_rx_index=(uart_rx_index+1)%UART_RX_BUFFER_SIZE;
	return rx_byte;
}

void uart_rx_error_check(UART_HandleTypeDef *huart)
{
	if(huart->RxState==HAL_UART_STATE_READY)
	{
		/* the DMA starts writing at the beginning again: without this the old buffer
		 * contents would be read once more (old frames with a valid CRC) */
		uart_rx_index=0;
		HAL_UART_Receive_DMA(huart,uart_rx_buffer,UART_RX_BUFFER_SIZE);
	}
}
