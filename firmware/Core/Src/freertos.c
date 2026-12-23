/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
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
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "cmsis_os.h"
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "heading.h"
#include "imu.h"
#include "motor.h"
#include "bt_link.h"
#include "odom_link.h"
#include "telemetry.h"
#include "tuning.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Speed and heading targets live in USER/APP/tuning.h. */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */
/* 栈溢出时由 Hook 写入，调试器里按符号读，不占串口。 */
volatile const char *g_stack_overflow_task;
/* USER CODE END Variables */
/* Definitions for ImuTask */
osThreadId_t ImuTaskHandle;
const osThreadAttr_t ImuTask_attributes = {
  .name = "ImuTask",
  /* 1.5KB：这个任务里跑 IMU 解析 + 蓝牙协议 + snprintf 拼帧，
   * Debug(-O0) 下峰值栈帧约 500B，1KB 余量太薄。 */
  .stack_size = 384 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};
/* Definitions for MotorTask */
osThreadId_t MotorTaskHandle;
const osThreadAttr_t MotorTask_attributes = {
  .name = "MotorTask",
  .stack_size = 256 * 4,
  .priority = (osPriority_t) osPriorityLow,
};

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

/* USER CODE END FunctionPrototypes */

void StartDefaultTask(void *argument);
void StartTask02(void *argument);

void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of ImuTask */
  ImuTaskHandle = osThreadNew(StartDefaultTask, NULL, &ImuTask_attributes);

  /* creation of MotorTask */
  MotorTaskHandle = osThreadNew(StartTask02, NULL, &MotorTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the ImuTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void *argument)
{
  /* USER CODE BEGIN StartDefaultTask */
  Imu_Init();
  Bt_Init();
  Telemetry_Init();
  Odom_Init();

  for(;;)
  {
    Imu_Poll();
    Bt_Poll();
    Bt_SendStatus();
    Telemetry_Update();
    Odom_Update();

    /*
     * 推进两路的发送队列。
     *
     * 收帧（Bt_Poll）和发帧（Bt_SendStatus / Odom_Update）现在都只是往队列
     * 里放，互不阻塞；真正的 DMA 启动集中在这里，所以收发不会互相挤掉帧。
     */
    Telemetry_Poll();
    Odom_Poll();

    osDelay(1);
  }
  /* USER CODE END StartDefaultTask */
}

/* USER CODE BEGIN Header_StartTask02 */
/**
* @brief Function implementing the MotorTask thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_StartTask02 */
void StartTask02(void *argument)
{
  /* USER CODE BEGIN StartTask02 */
  float v_mm_s;
  float w_dps;

  Heading_Init();
  Heading_SetTarget(DRIVE_HEADING_DEG);

  /*
   * 每 10ms 决定一次谁来控制电机：
   *   蓝牙已经接管 -> 直接下发它给的速度，超时/急停时它是 (0,0)
   *   从未收到过蓝牙帧 -> 走本地航向环
   * 这两个分支只能有一个写 Motor_SetTwist，否则会互相覆盖。
   */
  for(;;)
  {
    if (Bt_GetCommand(&v_mm_s, &w_dps) != 0U)
    {
      Motor_SetTwist(v_mm_s, w_dps);
    }
    else
    {
      Heading_Drive(DRIVE_SPEED_MMPS);
    }

    Motor_Update();
    osDelay(10);
  }
  /* USER CODE END StartTask02 */
}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */

/*
 * configCHECK_FOR_STACK_OVERFLOW = 2 时由内核调用。
 * 保留任务名指针，调试器里直接看 g_stack_overflow_task 就知道是谁溢出的。
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
  (void)xTask;
  g_stack_overflow_task = pcTaskName;

  taskDISABLE_INTERRUPTS();
  for (;;)
  {
  }
}

/* USER CODE END Application */

