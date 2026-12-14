#include <Queue.h>
#include <lisa_mem.h>
#include <string.h>

int queue_init(queue_t *Q, int size, int item_size)
{
	Q->head = 0;
	Q->tail = 0;
	Q->count = 0;
	Q->array = lisa_mem_alloc(size * sizeof(void *));
	for (int i = 0; i < size; i++) {
		Q->array[i] = (void *)lisa_mem_alloc(item_size);
	}

	if (Q->array != NULL) {
		Q->size = size;
		return 1;
	} else {
		Q->size = 0;
		return 0;
	}
}

int queue_free(queue_t *Q)
{
	for (int i = 0; i < Q->size; i++) {
		lisa_mem_free(Q->array[i]);
	}
	lisa_mem_free(Q->array);
	Q->head = 0;
	Q->tail = 0;
	Q->count = 0;
	Q->size = 0;
	Q->array = NULL;
	return 1;
}

int queue_clear(queue_t *Q)
{
	if (Q && Q->array) {
		Q->head = 0;
		Q->tail = 0;
		Q->count = 0;
		return 1;
	}
	return 0;
}

int queue_empty(queue_t *Q)
{
	if (Q->array == NULL) {
		return 1;
	}
	if (Q->count == 0)
		return 1;
	else
		return 0;
}

int queue_full(queue_t *Q)
{
	if (Q->array == NULL) {
		return 0;
	}
	return (Q->count == Q->size);
}

int queue_wait(queue_t *Q)
{
	if (Q->array == NULL) {
		return 0;
	}
	return Q->count;
}

int queue_size(queue_t *Q)
{
	if (Q->array == NULL) {
		return 0;
	}
	return Q->size;
}

int queue_expend(queue_t *Q, int expend_size, int item_size)
{
	if (Q->array == NULL) {
		return 0;
	}

	int head_bak = Q->head;
	int tail_bak = Q->tail;
	int count_bak = Q->count;
	int old_size = Q->size;
	int new_size = old_size + expend_size;

	// 需要重新整理
	void **array_bak = NULL;
	if(head_bak < tail_bak || ((head_bak == tail_bak) && (count_bak == old_size))) {
		array_bak = lisa_mem_alloc(count_bak * sizeof(void *));
		for (int i = 0; i < count_bak; i++) {
			array_bak[i] = (void *)lisa_mem_alloc(item_size);
			memcpy(array_bak[i], Q->array[Q->tail], item_size);
			Q->tail = (Q->tail + 1) % Q->size;
		}
	}

	for (int i = 0; i < old_size; i++) {
		lisa_mem_free(Q->array[i]);
	}
	lisa_mem_free(Q->array);
	Q->array = lisa_mem_alloc(new_size * sizeof(void *));
	for (int i = 0; i < new_size; i++) {
		Q->array[i] = (void *)lisa_mem_alloc(item_size);
	}

	// Update size
	Q->size += expend_size;

	if(array_bak) {
		Q->head = 0;
		Q->tail = 0;
		Q->count = 0;
		for(int i = 0; i < count_bak; i++) {
			memcpy(Q->array[Q->head], array_bak[i], item_size);
			Q->head = (Q->head + 1) % Q->size;
			Q->count++;

			lisa_mem_free(array_bak[i]);
		}
		lisa_mem_free(array_bak);
	}

	return 1;
}

int queue_enqueue(queue_t *Q, void *item, int item_size)
{
	if (Q->array == NULL) {
		return 0;
	}
	if (Q->count < Q->size) {
		memcpy(Q->array[Q->head], item, item_size);
		Q->head = (Q->head + 1) % Q->size;
		Q->count++;
		return 1;
	} else {
		return 0;
	}
}

int queue_dequeue(queue_t *Q, void *item, int item_size)
{
	if (Q->array == NULL) {
		return 0;
	}
	if (!queue_empty(Q)) {
		memcpy(item, Q->array[Q->tail], item_size);
		Q->tail = (Q->tail + 1) % Q->size;
		Q->count--;
		return 1;
	} else {
		return 0;
	}
}
