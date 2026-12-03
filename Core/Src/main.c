/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "usb_device.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "usbd_cdc_if.h"
#include <stdbool.h>
#include "usbd_core.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define ENUM_TIMEOUT_MS 1200U
#define SYNC_TIMEOUT_MS 2000U
#define SYNC_MAGIC 0xA5A5A5A5U

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
UART_HandleTypeDef hlpuart1;

/* USER CODE BEGIN PV */
extern USBD_HandleTypeDef hUsbDeviceFS;
static volatile bool application_requested;
static bool usb_device_started;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_LPUART1_UART_Init(void);

/* USER CODE BEGIN PFP */
static void send_response(void);
static bool erase_application_pages(uint32_t size);
static void check_application_request(void);
static void jump_to_application(void) __attribute__((noreturn));
void usb_cdc_clean_and_disconnect(void);
bool check_usb_boot_window(void);


/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  HAL_Init();
  SystemClock_Config();
  MX_GPIO_Init();
  CDC_ResetSync();
  MX_USB_DEVICE_Init();   /* Starts USB enumeration - your laptop will show a new
                              virtual COM port once this call returns. */
  usb_device_started = true;
  check_application_request();

  if(check_usb_boot_window()){
    jump_to_application();
  }

  uint32_t image_size;
  uint32_t size_start = HAL_GetTick();

  while(!CDC_GetFirmwareSize(&image_size)){
    check_application_request();
    if((HAL_GetTick() - size_start) > 5000U){
      Error_Handler();
    }
  }

  check_application_request();
  if(image_size == 0U || image_size > 0xF0000U){
    Error_Handler();
  }

  if (!erase_application_pages(image_size)) {
    Error_Handler();
  }

  uint32_t processed = 0U;
  uint8_t block[BLOCK_SIZE];
  uint8_t length;

  if(!CDC_BeginFirmwareReceive(image_size)){
    Error_Handler();
  }

  send_response();

  while(processed < image_size){
    check_application_request();
    uint32_t delay_start = HAL_GetTick();
    int8_t status;

    do{
      check_application_request();
      status = CDC_TakeBlock(block, &length);

      if(status < 0 || (HAL_GetTick() - delay_start) > 5000U){
        Error_Handler();
      }
    } while(status == 0);

    if(length == 0U || length > 8U || length > image_size - processed ||
       (length < 8U && length != image_size - processed)){
      Error_Handler();
    }

    uint64_t doubleword = 0U;
    for(uint8_t i = 0; i < 8U; i++){
      uint8_t value = (i <length) ? block[i] : 0xFFU;
      doubleword |= (uint64_t)value << (i * 8U);
    }

    uint32_t flash_address = 0x08010000U + processed;

    if(HAL_FLASH_Unlock() != HAL_OK){
      Error_Handler();
    }

    HAL_StatusTypeDef program_status = 
      HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, flash_address, doubleword);
    HAL_StatusTypeDef lock_status = HAL_FLASH_Lock();

    check_application_request();
    if(program_status != HAL_OK || lock_status != HAL_OK){
      Error_Handler();
    }

    processed += length;

    if(processed < image_size){
      if(!CDC_AllowNextBlock()){
        Error_Handler();
      }
    }

    send_response();
  }

  jump_to_application();
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure LSE Drive Capability
  */
  HAL_PWR_EnableBkUpAccess();
  __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_LOW);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSE|RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.LSEState = RCC_LSE_ON;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = 0;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_9;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLM = 5;
  RCC_OscInitStruct.PLL.PLLN = 71;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV6;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV4;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }

  /** Enable MSI Auto calibration
  */
  HAL_RCCEx_EnableMSIPLLMode();
}

/**
  * @brief LPUART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_LPUART1_UART_Init(void)
{

  /* USER CODE BEGIN LPUART1_Init 0 */

  /* USER CODE END LPUART1_Init 0 */

  /* USER CODE BEGIN LPUART1_Init 1 */

  /* USER CODE END LPUART1_Init 1 */
  hlpuart1.Instance = LPUART1;
  hlpuart1.Init.BaudRate = 209700;
  hlpuart1.Init.WordLength = UART_WORDLENGTH_7B;
  hlpuart1.Init.StopBits = UART_STOPBITS_1;
  hlpuart1.Init.Parity = UART_PARITY_NONE;
  hlpuart1.Init.Mode = UART_MODE_TX_RX;
  hlpuart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  hlpuart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  hlpuart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&hlpuart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN LPUART1_Init 2 */

  /* USER CODE END LPUART1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  HAL_PWREx_EnableVddIO2();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LD3_Pin|LD2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOG, USB_PowerSwitchOn_Pin|SMPS_V1_Pin|SMPS_EN_Pin|SMPS_SW_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LD3_Pin LD2_Pin */
  GPIO_InitStruct.Pin = LD3_Pin|LD2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : USB_OverCurrent_Pin SMPS_PG_Pin */
  GPIO_InitStruct.Pin = USB_OverCurrent_Pin|SMPS_PG_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOG, &GPIO_InitStruct);

  /*Configure GPIO pins : USB_PowerSwitchOn_Pin SMPS_V1_Pin SMPS_EN_Pin SMPS_SW_Pin */
  GPIO_InitStruct.Pin = USB_PowerSwitchOn_Pin|SMPS_V1_Pin|SMPS_EN_Pin|SMPS_SW_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOG, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
void usb_cdc_clean_and_disconnect(void) // Cleans up and disconnects the USB CDC interface
{
  USBD_DeInit(&hUsbDeviceFS);
  usb_device_started = false;

  HAL_Delay(50);

  HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
  HAL_NVIC_ClearPendingIRQ(OTG_FS_IRQn);
  __HAL_RCC_USB_OTG_FS_CLK_DISABLE();

}

bool check_usb_boot_window(void) // Checks if the USB boot window is active and waits for sync magic
{
  uint32_t current_time = HAL_GetTick();

  while(hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED){ // Wait for USB device to be configured
    check_application_request();
    if((HAL_GetTick() - current_time) >= ENUM_TIMEOUT_MS){
      usb_cdc_clean_and_disconnect();
      return true;
    }
  }
  
  uint32_t sync_time = HAL_GetTick();

  while((HAL_GetTick() - sync_time) < SYNC_TIMEOUT_MS){ // Wait for sync magic within timeout
    check_application_request();
    if(CDC_CheckSync()){ 
      if(CDC_SendACK() != USBD_OK){
        Error_Handler();
      }

      uint32_t ack_start = HAL_GetTick();
      while(!CDC_ACKComplete()){
        check_application_request();
        if((HAL_GetTick() - ack_start) >= 1000U){
          Error_Handler();
        }
      }
      
      return false;
    }
  }

  usb_cdc_clean_and_disconnect();
  return true;

}

static void send_response(void)
{
  check_application_request();
  if(CDC_ReceiveError() || CDC_SendACK() != USBD_OK){
    Error_Handler();
  }

  uint32_t start = HAL_GetTick();
  while(!CDC_ACKComplete()){
    check_application_request();
    if(CDC_ReceiveError() || (HAL_GetTick() - start) >= 1000U){
      Error_Handler();
    }
  }

  if(CDC_ReceiveError()){
    Error_Handler();
  }
  check_application_request();
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if(GPIO_Pin == B1_Pin){
    application_requested = true;
  }
}

__attribute__((naked, noreturn))
static void branch_to_application(uint32_t stack_pointer __attribute__((unused)),
                                  uint32_t reset_handler __attribute__((unused)))
{
  __asm volatile (
    "msr msp, r0\n"
    "cpsie i\n"
    "bx r1\n"
  );
}

static void check_application_request(void) // Check if application has been requested and branch if so
{
  if(application_requested){
    jump_to_application();
  }
}

static void jump_to_application(void)
{
  const uint32_t app_address = 0x08010000U;
  uint32_t stack_pointer = *(const volatile uint32_t *)app_address;
  uint32_t reset_handler = *(const volatile uint32_t *)(app_address + 4U);
  uint32_t reset_address = reset_handler & ~1U;

  if(stack_pointer <= 0x20000000U || stack_pointer > 0x20040000U ||
      (stack_pointer & 7U) != 0U || (reset_handler & 1U) == 0U ||
      reset_address < app_address || reset_address >= 0x08100000U){
    Error_Handler();
  }

  if(HAL_FLASH_Lock() != HAL_OK){
    Error_Handler();
  }
  if(usb_device_started){
    usb_cdc_clean_and_disconnect();
  }
  if(HAL_RCC_DeInit() != HAL_OK || HAL_DeInit() != HAL_OK){
    Error_Handler();
  }

  __disable_irq();
  SysTick->CTRL = 0U;
  SysTick->LOAD = 0U;
  SysTick->VAL = 0U;

  for(uint32_t i = 0; i < sizeof(NVIC->ICER) / sizeof(NVIC->ICER[0]); i++){
    NVIC->ICER[i] = 0xFFFFFFFFU;
    NVIC->ICPR[i] = 0xFFFFFFFFU;
  }
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
  SCB->VTOR = app_address;
  __DSB();
  __ISB();
  __set_CONTROL(0U);
  __ISB();
  branch_to_application(stack_pointer, reset_handler);
}

static bool erase_application_pages(uint32_t size)
{
  const uint32_t page_size = 0x800U;
  const uint32_t first_page = 32U;
  const uint32_t pages_in_bank = 256U;
  const uint32_t max_size = 0xF0000U;

  
  if (size == 0U || size > max_size ||
      *(const volatile uint16_t *)FLASH_SIZE_DATA_REGISTER != 1024U ||
      (SYSCFG->MEMRMP & SYSCFG_MEMRMP_FB_MODE) != 0U) {
    return false;
  }

  uint32_t pages = (size + page_size - 1U) / page_size;
  FLASH_EraseInitTypeDef erase = {0};
  uint32_t page_error = 0U;

  check_application_request();
  if(HAL_FLASH_Unlock() != HAL_OK){
    return false;
  }

  erase.TypeErase = FLASH_TYPEERASE_PAGES;
  erase.NbPages = 1U;
  HAL_StatusTypeDef status = HAL_OK;
  for(uint32_t i = 0U; i < pages; i++){
    uint32_t page = first_page + i;
    erase.Banks = (page < pages_in_bank) ? FLASH_BANK_1 : FLASH_BANK_2;
    erase.Page = page % pages_in_bank;
    status = HAL_FLASHEx_Erase(&erase, &page_error);
    if(application_requested){
      check_application_request();
    }
    if(status != HAL_OK){
      break;
    }
  }

  HAL_StatusTypeDef lock_status = HAL_FLASH_Lock();
  return status == HAL_OK && lock_status == HAL_OK;
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
