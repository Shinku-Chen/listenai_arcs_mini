#ifndef __EVS_QUEUE_H
#define __EVS_QUEUE_H

#include <stdio.h>
#include <stdlib.h>

// typedef struct ITEM {
//     void * statellite;
// } item_t;

typedef struct QUEUE {
	int head;
	int tail;
	int count;
	int size;
	void **array;
} queue_t;

int queue_init(queue_t *Q, int size, int item_size);
int queue_free(queue_t *Q);
int queue_clear(queue_t *Q);
int queue_empty(queue_t *Q);
int queue_full(queue_t *Q);
int queue_wait(queue_t *Q);
int queue_size(queue_t *Q);
int queue_expend(queue_t *Q, int expend_size, int item_size);
int queue_enqueue(queue_t *Q, void *item, int item_size);
int queue_dequeue(queue_t *Q, void *item, int item_size);

#endif  //__EVS_QUEUE_H
