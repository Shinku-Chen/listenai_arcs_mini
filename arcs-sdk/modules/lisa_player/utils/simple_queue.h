#ifndef _AUDIO_PLAYER_UTILS_SIMPLE_QUEUE_H_
#define _AUDIO_PLAYER_UTILS_SIMPLE_QUEUE_H_

#include <lisa_mutex.h>

typedef void *QueueData;

typedef struct QueueNode {
	QueueData _data;  //用来存储数据
	struct QueueNode *_next;  //用来指向下一个结构体
} QueueNode;

typedef struct SimpleQueue {
	QueueNode *_head;  //存放整个队列的队头
	QueueNode *_tail;  //存放整个队列的队尾
	lisa_mutex_t *lock;
} SimpleQueue;

//初始化
int QueueInit(SimpleQueue *pq);

//销毁
void QueueUnInit(SimpleQueue *pq);

//入队
int QueuePush(SimpleQueue *pq, QueueData data);

//出队
QueueData QueuePop(SimpleQueue *pq);

//返回1是空，返回0是非空
int QueueEmpty(SimpleQueue *pq);

#endif
