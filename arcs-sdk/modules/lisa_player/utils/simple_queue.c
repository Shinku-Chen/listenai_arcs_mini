#include <stdlib.h>
#include "simple_queue.h"
#include <lisa_mem.h>
#include <lisa_typedef.h>

//初始化
int QueueInit(SimpleQueue *pq)
{
	if (pq == NULL) {
		return -1;
	}
	pq->_head = pq->_tail = NULL;  //队头和队尾指向空指针
	pq->lock = lisa_mutex_create();
	return pq->lock == NULL ? -1 : 0;
}

//销毁
void QueueUnInit(SimpleQueue *pq)
{
	if (pq == NULL) {
		return;
	}
	if (pq->lock == NULL) {
		pq->_head = pq->_tail = NULL;
		return;
	}
	lisa_mutex_lock(pq->lock, LISA_OS_WAIT_FOREVER);
	QueueNode *cur = pq->_head;
	while (cur) {
		QueueNode *next = cur->_next;
		lisa_mem_free(cur);
		cur = next;
	}
	pq->_head = pq->_tail = NULL;
	lisa_mutex_unlock(pq->lock);
	lisa_mutex_delete(pq->lock);
}

//入队
int QueuePush(SimpleQueue *pq, QueueData data)
{
	if (pq == NULL || pq->lock == NULL || data == NULL) {
		return -1;
	}
	QueueNode *newnode = (QueueNode *)lisa_mem_alloc(sizeof(QueueNode));  //为新节点申请内存空间
	if (newnode == NULL)  //判断内存空间是否申请成功
	{
		return -1;
	}
	lisa_mutex_lock(pq->lock, LISA_OS_WAIT_FOREVER);
	newnode->_data = data;  //新节点储存数据
	newnode->_next = NULL;  //新节点的下一个指向NULL，即新节点作为队尾
	if (pq->_head == NULL)  //将新节点入队
	{
		pq->_head = pq->_tail = newnode;
	} else {
		pq->_tail->_next = newnode;
		pq->_tail = newnode;
	}
	lisa_mutex_unlock(pq->lock);
	return 0;
}

//出队
QueueData QueuePop(SimpleQueue *pq)
{
	if (pq == NULL || pq->_head == NULL) {
		return NULL;
	}
	lisa_mutex_lock(pq->lock, LISA_OS_WAIT_FOREVER);
	QueueNode *head = pq->_head;
	QueueNode *next = head->_next;
	QueueData data = head->_data;
	lisa_mem_free(head);
	pq->_head = next;
	if (pq->_head == NULL) {
		pq->_tail = NULL;
	}
	lisa_mutex_unlock(pq->lock);
	return data;
}

//返回1是空，返回0是非空
int QueueEmpty(SimpleQueue *pq)
{
	if (pq == NULL || pq->_head == NULL) {
		return 0;
	}
	return 1;
}
