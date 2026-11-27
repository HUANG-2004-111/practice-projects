/********************************************************
 * 测试控制舵机的角度, 让舵机在两个角度之间做周期性旋转
 ********************************************************/
#include "stm32f10x.h"
#include "usart.h"
#include "sys_tick.h"
#include "fashion_star_uart_servo.h"
#include "OLED.h"
#define RX_BUFFER_SIZE 64
// 定义接收缓冲区大小
uint16_t xx,yy;
char RxBuffer[RX_BUFFER_SIZE];  // 接收数据的缓冲区
volatile uint8_t RxIndex = 0;   // 接收数据的索引

// 串口接收状态机定义
typedef enum {
    STATE_WAIT_HEADER,        //等待帧头
    STATE_RECEIVE_DATA,			//接收数据部分
    STATE_WAIT_TAIL     		//等待帧尾
} ReceiveState;

ReceiveState state = STATE_WAIT_HEADER;			//当前接收状态
uint8_t data_received = 0;								//接受完数据帧标志位

// 屏幕尺寸和中心坐标
#define SCREEN_WIDTH  320
#define SCREEN_HEIGHT 240
#define SCREEN_CENTER_X (SCREEN_WIDTH / 2)   // 中心X = 160
#define SCREEN_CENTER_Y (SCREEN_HEIGHT / 2)  // 中心Y = 120

// 舵机角度限制（根据实际舵机调整）
#define HORIZONTAL_MIN_ANGLE -90  // 水平最小角度（左极限）
#define HORIZONTAL_MAX_ANGLE 90   // 水平最大角度（右极限）
#define VERTICAL_MIN_ANGLE -45    // 垂直最小角度（下极限）
#define VERTICAL_MAX_ANGLE 45     // 垂直最大角度（上极限）
// 使用串口1作为舵机控制的端口
// <接线说明>
// STM32F103 PA9(Tx)    <----> 总线伺服舵机转接板 Rx
// STM32F103 PA10(Rx)   <----> 总线伺服舵机转接板 Tx
// STM32F103 GND        <----> 总线伺服舵机转接板 GND
// STM32F103 V5         <----> 总线伺服舵机转接板 5V9
// <注意事项>
// 使用前确保已设置usart.h里面的USART1_ENABLE为1
Usart_DataTypeDef* servo_usart = &usart1; 

// 使用串口2作为日志输出的端口
// <接线说明>
// STM32F103 PA2(Tx) <----> USB转TTL Rx
// STM32F103 PA3(Rx) <----> USB转TTL Tx
// STM32F103 GND     <----> USB转TTL GND
// STM32F103 V5      <----> USB转TTL 5V (可选)
Usart_DataTypeDef* logging_usart = &usart2;

// 重定向c库函数printf到串口，重定向后可使用printf函数
int fputc(int ch, FILE *f)
{
    while((logging_usart->pUSARTx->SR&0X40)==0){}
    /* 发送一个字节数据到串口 */
    USART_SendData(logging_usart->pUSARTx, (uint8_t) ch);
    /* 等待发送完毕 */
    // while (USART_GetFlagStatus(USART1, USART_FLAG_TC) != SET);       
    return (ch);
}
// 串口接收中断处理函数
void USART2_IRQHandler(void) 
	{
    if (USART_GetITStatus(USART2, USART_IT_RXNE) != RESET) 
		 {
        uint8_t received = USART_ReceiveData(USART2);  // 接收数据

        switch (state) 
			  {
            case STATE_WAIT_HEADER:      // 等待帧头
                if (received == 0x2C)    // 检测到帧头
					 {  
                    state = STATE_RECEIVE_DATA;//设置状态为开始接收数据
                    RxIndex = 0;
                }
                break;

            case STATE_RECEIVE_DATA:      // 开始接收数据
                if (received == 0x5B)     // 检测到帧尾
					 {  
                    state = STATE_WAIT_TAIL; //设置状态为等待帧尾
                    data_received = 1;   		//接收完数据标志位置1
                } 
					 else 
					 {
                    if (RxIndex < RX_BUFFER_SIZE - 1) 
						  {
                        RxBuffer[RxIndex++] = received;  //如果接收到的数据不是桢尾，那就一直把数据存在缓冲区里
                    }
                }
                break;

            case STATE_WAIT_TAIL:			   //接收到等待帧尾就重新设置为等待帧头，如此循环接收
                if (received == 0x5B)
					 {
                    state = STATE_WAIT_HEADER; 
                } 
					 else 
					 {
                    state = STATE_WAIT_HEADER;
                }
                break;
				}
		}
	}	

// 处理接收到的数据
void Process_Received_Data(void) 
	{
   if (data_received) 
		{
        // 解析数据
        if (RxIndex >= 4)    // 至少有4个字节的数据（x的高字节、低字节，y的高字节、低字节）
		  {  
            // 合成x坐标
            uint16_t x_high = RxBuffer[0];
            uint16_t x_low = RxBuffer[1];
            xx = (x_high << 8) | x_low;
            // 合成y坐标
            uint16_t y_high = RxBuffer[2];
            uint16_t y_low = RxBuffer[3];
            yy = (y_high << 8) | y_low;

        }
        // 重置接收状态
        data_received = 0;
        RxIndex = 0;
        state = STATE_WAIT_HEADER;
      }
	}

// 坐标转角度函数
void ConvertCoordinatesToAngles(int16_t x, int16_t y, float *h_angle, float *v_angle) 
	{
    // 计算相对于中心的坐标偏差
    int16_t dx = x - SCREEN_CENTER_X;  // -160 ~ +160
    int16_t dy = y - SCREEN_CENTER_Y;  // -120 ~ +120
    
    // 线性映射：将坐标偏差转换为舵机角度
    // 水平角度：dx为正（右）时，舵机右转（正角度）
    *h_angle = (float)dx / SCREEN_CENTER_X * HORIZONTAL_MAX_ANGLE;
    
    // 垂直角度：dy为正（下）时，舵机上转（正角度）
    *v_angle = (float)dy / SCREEN_CENTER_Y * VERTICAL_MAX_ANGLE;
    
    // 角度限幅保护
    if (*h_angle < HORIZONTAL_MIN_ANGLE) *h_angle = HORIZONTAL_MIN_ANGLE;
    if (*h_angle > HORIZONTAL_MAX_ANGLE) *h_angle = HORIZONTAL_MAX_ANGLE;
    if (*v_angle < VERTICAL_MIN_ANGLE)   *v_angle = VERTICAL_MIN_ANGLE;
    if (*v_angle > VERTICAL_MAX_ANGLE)   *v_angle = VERTICAL_MAX_ANGLE;
	}

//// 舵机控制相关的参数
// 运行时间ms  
// 可以尝试修改设置更小的运行时间，例如500ms
uint16_t interval=300;
// 舵机执行功率 单位mV 默认为0   
uint16_t power = 0;

int main (void)
{
	 int i=0,j=90,w=1;
    // 嘀嗒定时器初始化
    SysTick_Init();
    // 串口初始化
    Usart_Init();
	/**
  * @brief  OLED显示数字（十进制，带符号数）
  * @param  Line 起始行位置，范围：1~4
  * @param  Column 起始列位置，范围：1~16
  * @param  Number 要显示的数字，范围：-2147483648~2147483647
  * @param  Length 要显示数字的长度，范围：1~10
  * @retval 无
  */
	 OLED_Init();
			
    while (1)
		 {
			USART2_IRQHandler();
			Process_Received_Data();
	//	OLED_ShowSignedNum(1,1,xx,5);
	//	OLED_ShowSignedNum(2,1,yy,5);
			
			  // 坐标转角度
        float h_angle, v_angle;
        ConvertCoordinatesToAngles(xx, yy, &h_angle, &v_angle);
        
        // 在OLED上显示计算出的角度
        //  OLED_ShowSignedNum(3,1,(int16_t)h_angle,5);  // 水平角度
        //  OLED_ShowSignedNum(4,1,(int16_t)v_angle,5);  // 垂直角度
		  // 控制舵机转动
        //   if (xx != 0 && yy != 0) {  // 确保接收到有效坐标
        // 使用FSUS协议控制舵机
        // 假设ID=0为水平舵机，ID=1为垂直舵机
        FSUS_SetServoAngle(servo_usart, 0, 60, interval, power);
        FSUS_SetServoAngle(servo_usart, 1, -30, interval, power);
					 // 等待动作完成
        
						// 等待2s
					
		//	FSUS_SetServoAngle(servo_usart, 0, 90, interval, power);
		//	FSUS_SetServoAngle(servo_usart, 1, 90, interval, power);
      // 简易角度控制指令，控制0和1号舵机

				
        // 等待动作完成
  /*      
			SysTick_DelayMs(interval);
				i+=10*w;
				j-=10*w;
				
	*/
		//		OLED_ShowChar(1,1,'A');
		//		OLED_ShowChar(1, 2, ':');
		//		OLED_ShowChar(2, 1, 'B');
		//		OLED_ShowChar(2, 2, ':');
		//		OLED_ShowSignedNum(1, 3, i, 3);
		//		OLED_ShowSignedNum(2, 3, j, 3);
		/*		if(i==90&j==0)
				{
				   w=-w;
				   else
					if(i==0&j==90)
				   w=-w;						
				}
		*/

// 			等待2s
//        	SysTick_DelayMs(2000);


// 			简易角度控制指令，控制0和1号舵机
//          FSUS_SetServoAngle(servo_usart, 0, -50.0, interval, power);
//				FSUS_SetServoAngle(servo_usart, 1, 50.0, interval, power);
// 			等待动作完成
//          SysTick_DelayMs(interval);

// 		   等待2s
//          SysTick_DelayMs(2000);
			
  }


}
		


   
 
   