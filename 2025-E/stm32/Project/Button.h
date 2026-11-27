#ifndef BUTTON_H
#define BUTTON_H

#include "stm32f10x.h"

// 按键引脚定义
#define BUTTON1_PIN    GPIO_Pin_3
#define BUTTON2_PIN    GPIO_Pin_4
#define BUTTON3_PIN    GPIO_Pin_5
#define BUTTON4_PIN    GPIO_Pin_6
#define BUTTON5_PIN    GPIO_Pin_7
#define BUTTON_PORT    GPIOB
#define BUTTON_RCC     RCC_APB2Periph_GPIOB

// 外部中断线定义
#define BUTTON1_EXTI_LINE    EXTI_Line3
#define BUTTON2_EXTI_LINE    EXTI_Line4
#define BUTTON3_EXTI_LINE    EXTI_Line5
#define BUTTON4_EXTI_LINE    EXTI_Line6
#define BUTTON5_EXTI_LINE    EXTI_Line7
#define BUTTON_EXTI_PORT     GPIO_PortSourceGPIOB

// 角度的步长设置
#define ANGLE_STEP 0.5f            // 角度的步长
#define MIN_ANGLE -50.0f           // 最小角度范围
#define MAX_ANGLE 50.0f            // 最大角度范围

// 全局变量声明
extern uint8_t selected_servo;     // 选择的舵机(0/1)
extern float servo0_angle;         // 舵机0角度偏移量
extern float servo1_angle;         // 舵机1角度偏移量

// 函数声明
void Button_Init(void);
void EXTI3_IRQHandler(void);
void EXTI4_IRQHandler(void);
void EXTI9_5_IRQHandler(void);



// 新增：定义计时标志和计时计数器
extern uint8_t button2_timer_start;
extern uint8_t button3_timer_start;
extern uint8_t button4_timer_start;
extern uint8_t button5_timer_start;
extern uint16_t button2_timer_cnt;
extern uint16_t button3_timer_cnt;
extern uint16_t button4_timer_cnt;
extern uint16_t button5_timer_cnt;

#endif
