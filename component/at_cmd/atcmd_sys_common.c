/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "atcmd_service.h"
#include "ameba_flashcfg.h"
#include "atcmd_sys_common.h"
#include "ameba_rtos_version.h"
#include "build_info.h"
#include "atcmd_sys.h"
#include "sys_api.h"
#include "stdlib.h"
//#include "FreeRTOS.h"
#include "os_wrapper_specific.h"
#ifdef CONFIG_CONSOLE_DEFERRED_SUPPORT
#include "console_deferred.h"
#endif
#if (configGENERATE_RUN_TIME_STATS == 1)
#include "task.h"
#endif

extern u32 cmd_dump_word(u16 argc, u8  *argv[]);
extern u32 cmd_write_word(u16 argc, u8  *argv[]);

/*
 * Tag length must not exceed LOG_TAG_MAX_LEN.
 * Otherwise, retrieving the log level based on tag name will get unexpected value (RTK_LOG_DEFAULT_LEVEL).
 */
static const char *const TAG = "AT-SYSCOM";

#if !defined(CONFIG_INIC_NO_FLASH) && !defined(CONFIG_MP_SHRINK)
#if (configGENERATE_RUN_TIME_STATS == 1)
typedef struct delta_status_s {
	int running_tick;
	const char *name;
	char bak_name[32];
	void *task;
	int task_id;
	int priority;
	eTaskState state;
} delta_status_t;

#define TASK_CNT 64
typedef struct task_status_s {
	TaskStatus_t status[2][TASK_CNT];
	TaskStatus_t *last;
	TaskStatus_t *curr;
	int last_cnt;
	int curr_cnt;
	delta_status_t delta[TASK_CNT];
} task_status_t;

typedef struct status_cmd_para_s {
	int time;
	int count;
} status_cmd_para_t;
#endif /* configGENERATE_RUN_TIME_STATS */
#endif /* !CONFIG_INIC_NO_FLASH && !CONFIG_MP_SHRINK */

#if !defined(CONFIG_INIC_NO_FLASH) && !defined(CONFIG_MP_SHRINK)
#if (configGENERATE_RUN_TIME_STATS == 1)
static task_status_t *task_status = NULL;
static void *top_exit_sema = NULL;
static u32 last_tick = 0;
static status_cmd_para_t para_in;

TaskStatus_t *find_status(UBaseType_t id, TaskStatus_t *status, int cnt)
{
	for (int i = 0; i < cnt; i++) {
		if (id == status[i].xTaskNumber) {
			return &status[i];
		}
	}

	return NULL;
}

delta_status_t *find_free_delta(delta_status_t *delta, int cnt)
{
	for (int i = 0; i < cnt; i++) {
		if (delta[i].task == NULL) {
			return &delta[i];
		}
	}

	return NULL;
}

static int update_status(void)
{
	delta_status_t *deltaone = NULL;
	/* init */
	if (task_status->last == NULL && task_status->curr == NULL) {
		task_status->last = task_status->status[0];
		task_status->curr = task_status->status[1];
	}

	if (uxTaskGetNumberOfTasks() > TASK_CNT) {
		RTK_LOGS(NOTAG, RTK_LOG_WARN, "number of tasks : %d(exceed TASK_CNT)! Please enlarge TASK_CNT\r\n", uxTaskGetNumberOfTasks());
		return -1;
	}

	/* update last */
	task_status->last_cnt = task_status->curr_cnt;
	TaskStatus_t *tmp = task_status->last;
	task_status->last = task_status->curr;
	task_status->curr = tmp;

	/* update curr */
	task_status->curr_cnt = uxTaskGetNumberOfTasks();
	task_status->curr_cnt = uxTaskGetSystemState(task_status->curr, task_status->curr_cnt, NULL);
	memset(task_status->delta, 0, TASK_CNT * sizeof(delta_status_t));

	/* update delta */
	if (task_status->last_cnt > 0) {
		for (int i = 0; i < task_status->curr_cnt; i++) {
			/* find in last */
			TaskStatus_t *lastone = find_status(task_status->curr[i].xTaskNumber, task_status->last, task_status->last_cnt);

			delta_status_t *deltanew = find_free_delta(task_status->delta, TASK_CNT);
			deltanew->task = task_status->curr[i].xHandle;
			deltanew->name = task_status->curr[i].pcTaskName;
			deltanew->task_id = task_status->curr[i].xTaskNumber;
			deltanew->running_tick = 0;
			deltanew->state = task_status->curr[i].eCurrentState;
			deltanew->priority = task_status->curr[i].uxCurrentPriority;
			strncpy(deltanew->bak_name, deltanew->name, 31);
			deltaone = deltanew;

			if (deltaone && lastone) {
				deltaone->running_tick = task_status->curr[i].ulRunTimeCounter - lastone->ulRunTimeCounter;
				deltaone->state = task_status->curr[i].eCurrentState;
			} else if (deltaone && !lastone) {
				deltaone->running_tick = task_status->curr[i].ulRunTimeCounter;
				deltaone->state = task_status->curr[i].eCurrentState;
			}
		}
	}

	return 0;
}

void print_delta(int delta_tick)
{
	char c_state[5] = {'R', 'r', 'b', 's', 'D'};
	char CPU_decimal_string[3] = {0};
	int CPU_1000, CPU_integer, CPU_decimal;

	at_printf("%s\t%s\t%s\t%s\n\r", "task name", "state", "prio", "CPU%");
	for (int i = 0; i < TASK_CNT; i++) {
		memset(CPU_decimal_string, 0, sizeof(CPU_decimal_string));
		CPU_1000 = (float)task_status->delta[i].running_tick * 100 / (float)delta_tick * 100;
		CPU_integer = CPU_1000 / 100;
		CPU_decimal = CPU_1000 % 100;

		for (int j = 0; j < 2; j++) {
			CPU_decimal *= 10;
			CPU_decimal_string[j] = CPU_decimal / 100 + 48; // number to ASCII
			CPU_decimal = CPU_decimal % 100;
		}

		if (task_status->delta[i].task != NULL) {
			at_printf("%s\t%c\t%d\t%d.%s\r\n", task_status->delta[i].bak_name, c_state[task_status->delta[i].state], task_status->delta[i].priority,
					  CPU_integer, CPU_decimal_string);
		}
	}
}

void cpu_stat_thread(void *dummy)
{
	status_cmd_para_t *ppara = rtos_mem_malloc(sizeof(status_cmd_para_t));
	if (NULL == ppara) {
		RTK_LOGS(NOTAG, RTK_LOG_ERROR, "%s malloc failed\r\n", __FUNCTION__);
		goto end;
	}
	memcpy(ppara, dummy, sizeof(status_cmd_para_t));
	last_tick = portGET_RUN_TIME_COUNTER_VALUE();
	while ((rtos_sema_take((rtos_sema_t)top_exit_sema, ppara->time * 1000) == RTK_FAIL)) {
		if (update_status()) {
			continue;
		}
		int delta_tick =  portGET_RUN_TIME_COUNTER_VALUE() - last_tick;
		last_tick = portGET_RUN_TIME_COUNTER_VALUE();
		print_delta(delta_tick);

		if (0 < ppara->count) {
			ppara->count--;
		} else if (0 == ppara->count) {
			break;
		}
	}
	rtos_mem_free(ppara);

end:
	rtos_sema_delete((rtos_sema_t)top_exit_sema);
	top_exit_sema = NULL;
	rtos_mem_free(task_status);
	task_status = NULL;
	rtos_task_delete(NULL);
}
#endif /* configGENERATE_RUN_TIME_STATS */


#if (configGENERATE_RUN_TIME_STATS == 1)
static void at_cpuload_help(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "AT+CPULOAD=<mode>[,<time_intval>,<counter>]\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "\t<mode>:\t[0,2]\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "\t<time_intval>:\tIn sec\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "\t<counter>\t0 means infinit\r\n");
}

/****************************************************************
AT command process:
    AT+CPULOAD
    [+CPULOAD]: OK
****************************************************************/
void at_cpuload(u16 argc, char **argv)
{
	const int mode_idx = 1, time_idx = 2, count_idx = 3;
	int error_no = 0;
	enum atcmd_cpuload_type_e top_mode = atcmd_cpuload_type_invalid;

	para_in.time = 1;
	para_in.count = -1;

	if (argc > 4 || argc < 2) {
		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS,
				 "[top]Usage: top=mode,time,count\n\r mode: 0, start count cpu usage every [time] second.\r\n mode: 1, stop mode 0.\r\n mode: 2: start count cpu usage.\r\n mode: 3: stop mode 2.\r\n "
				 "time: CPU statistics interval.Default 1. unit(s) \r\n count: CPU statistics count, default until stop or 1,2,3...");
		error_no = 1;
		goto end;
	}

	if (strlen(argv[mode_idx]) != 0) {
		top_mode = atoi(argv[mode_idx]);
	}
	if (argc > time_idx && strlen(argv[time_idx]) != 0) {
		para_in.time = (atoi(argv[2])) > 0 ? (atoi(argv[2])) : 1;
	}
	if (argc > count_idx && strlen(argv[count_idx]) != 0) {
		para_in.count = (atoi(argv[3])) > 0 ? (atoi(argv[3])) - 1 : -1;
	}

	if (NULL == task_status) {
		task_status = (task_status_t *)rtos_mem_malloc(sizeof(task_status_t));
		if (NULL == task_status) {
			RTK_LOGS(NOTAG, RTK_LOG_INFO, "Memory failure for task_status\r\n");
			error_no = 2;
			goto end;
		}
	}

	at_printf("current mode: %d time: %d(s) count: %d (-1 for infinite)\r\n", top_mode, para_in.time, para_in.count);
	switch (top_mode) {
	case atcmd_cpuload_type_update:
		if (top_exit_sema)	{
			break;
		}
		memset(task_status, 0, sizeof(task_status_t));
		if (update_status()) {
			error_no = 4;
			break;
		}
		rtos_sema_create(&top_exit_sema, 0, 1);
		rtos_task_create(NULL, ((const char *)"cpu_stat_thread"), cpu_stat_thread, &para_in, 4096 * 4, configMAX_PRIORITIES - 1);
		break;
	case atcmd_cpuload_type_sema:
		if (top_exit_sema) {
			rtos_sema_give((rtos_sema_t) top_exit_sema);
		}
		break;
	case atcmd_cpuload_type_tick:
		if (top_exit_sema)	{
			break;
		}
		memset(task_status, 0, sizeof(task_status_t));
		last_tick = portGET_RUN_TIME_COUNTER_VALUE();
		if (update_status()) {
			error_no = 4;
		}
		break;
	case atcmd_cpuload_type_stop:
		if (top_exit_sema)	{
			break;
		}
		if (update_status()) {
			error_no = 4;
			break;
		}
		print_delta(portGET_RUN_TIME_COUNTER_VALUE() - last_tick);
		last_tick = portGET_RUN_TIME_COUNTER_VALUE();
		rtos_mem_free(task_status);
		task_status = NULL;
		break;
	default:
		error_no = 3;
		break;
	}

end:
	if (error_no == 0) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
		if (error_no == 1 || error_no == 3) {
			at_cpuload_help();
		}
	}
}
#endif
#endif /* !CONFIG_INIC_NO_FLASH && !CONFIG_MP_SHRINK */

/****************************************************************
AT command process:
    AT+RREG
    [+RREG]: OK
    Read register value.
****************************************************************/
void at_rreg(u16 argc, char **argv)
{
	int error_no = 0;

	if (argc == 1) {
		RTK_LOGS(NOTAG, RTK_LOG_WARN, "[RREG] Error parameters\r\n");
		error_no = 1;
		goto end;
	}

	if (argc < 2 || argc > 4) {
		RTK_LOGS(NOTAG, RTK_LOG_WARN, "[RREG] Error parameters\r\n");
		error_no = 1;
		goto end;
	}

	cmd_dump_word((u16)(argc - 1), (u8 **)&argv[1]);

end:
	if (error_no == 0) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

/****************************************************************
AT command process:
    AT+WREG
    [+WREG]: OK
    Write register value.
****************************************************************/
void at_wreg(u16 argc, char **argv)
{
	int error_no = 0;

	if (argc != 3) {
		RTK_LOGS(NOTAG, RTK_LOG_WARN, "[WREG] Error parameters\r\n");
		error_no = 1;
		goto end;
	}

	cmd_write_word((u16)(argc - 1), (u8 **)&argv[1]);

end:
	if (error_no == 0) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

/****************************************************************
AT command process:
    AT+RST
    [+RST]: OK
    Then the board should re-start right now.
****************************************************************/
void at_rst(u16 argc, char **argv)
{
	UNUSED(argc);
	UNUSED(argv);
	at_printf(ATCMD_OK_END_STR);
	sys_reset();
}

static void at_log_help(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "AT+LOG=<get_set>,<module>[,<log_level>]\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "\t<get_set>:\t0-get, 1-set, 2-print all, 3-clear all, 4-console dropped chars\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "\t<module>:\t*-each module, others-specific module\r\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "\t<log_level>:\t[0,5], only applicable for set mode\r\n");
}

/****************************************************************
AT command process:
    AT+LOG
    [+LOG]: OK
    Set or get the log level of specific module / all modules.
****************************************************************/
void at_log(u16 argc, char **argv)
{
	int ret = 0, error_no = 0;
	enum atcmd_log_type_e mode = atcmd_log_type_invalid;
	rtk_log_level_t log_level;

	if (argc < 2) {
		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] ERROR arg: \r\n");
		error_no = 1;
		goto end;
	}

	if ((argc > 1) && (argv[1] != NULL)) {
		mode = (enum atcmd_log_type_e)atoi(argv[1]);
	}

	switch (mode) {
	/* Get. */
	case atcmd_log_type_get:
		if ((argc != 3) || (strlen(argv[2]) == 0)) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Invalid get parameters.\r\n");
			error_no = 1;
			goto end;
		}
		log_level = rtk_log_level_get(argv[2]);
		at_printf("<%s> level is %d\r\n", argv[2], log_level);
		break;

	/* Set. */
	case atcmd_log_type_set:
		if ((argc != 4) || (strlen(argv[2]) == 0) || (strlen(argv[3]) == 0)) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Invalid set parameters.\r\n");
			error_no = 1;
			goto end;
		}
		log_level = (rtk_log_level_t)atoi(argv[3]);
		ret = rtk_log_level_set(argv[2], log_level);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Failed when set.\r\n");
			error_no = 2;
			goto end;
		}
		break;

	/* Print all. */
	case atcmd_log_type_print_all:
		if (argc != 2) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Invalid parameter number.\r\n");
			error_no = 1;
			goto end;
		}
		rtk_log_array_print(rtk_log_tag_array);
		break;

	/* Clean all. */
	case atcmd_log_type_clear_all:
		if (argc != 2) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Invalid parameter number.\r\n");
			error_no = 1;
			goto end;
		}
		rtk_log_array_clear();
		break;

#ifdef CONFIG_CONSOLE_DEFERRED_SUPPORT
	/* Characters of this core's deferred console that were dropped because the ringbuf was full. */
	case atcmd_log_type_console_drop:
		if (argc != 2) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Invalid parameter number.\r\n");
			error_no = 1;
			goto end;
		}
		at_printf("console dropped %u chars\r\n", (unsigned int)console_deferred_dropped());
		break;
#endif

	/* Invalid. */
	default:
		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Invalid mode %d.\r\n", mode);
		error_no = 1;
		goto end;
	}

//	RTK_LOGA(NOTAG, "[LOG] Test always level\r\n");
//	RTK_LOGE(NOTAG, "[LOG] Test error level\r\n");
//	RTK_LOGW(NOTAG, "[LOG] Test warning level\r\n");
//	RTK_LOGI(NOTAG, "[LOG] Test info level\r\n");
//	RTK_LOGD(NOTAG, "[LOG] Test debug level\r\n");
//	RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "[LOG] Test LOG_ITEMS\r\n");

end:
	if (error_no == 0) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
		at_log_help();
	}
}

#ifndef CONFIG_MP_SHRINK
static void at_tickps_help(void)
{
	RTK_LOGS(NOTAG, RTK_LOG_WARN, "\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "AT+TICKPS=<type>[,<parameters>]\r\n"
			 "\tTypes:\r\n"
			 "\t\t<type1>: R, A\r\n"
			 "\t\t\tParameters: (none) or [lock_id|ALL]\r\n"
			 "\t\t<type2>: GET\r\n"
			 "\t\t\tParameters: (none)\r\n"
			 "\t\t<type3>: TYPE\r\n"
			 "\t\t\tParameters: <CG|PG>\r\n"
			 "\t\t<type4>: DSLP, TIMER\r\n"
			 "\t\t\tParameters: (none) or [max] or [min,max] (in ms)\r\n\n"

			 "\tCommands Descriptions:\r\n"
			 "\t\tR\t: Release wakelock, default lock_id PMU_OS\r\n"
			 "\t\tA\t: Acquire wakelock, default lock_id PMU_OS\r\n"
			 "\t\tGET\t: Get wakelock and deepwakelock status\r\n"
			 "\t\tTYPE\t: Set sleep type\r\n"
			 "\t\tDSLP\t: Enter deep-sleep mode\r\n"
			 "\t\tTIMER\t: Enter sleep mode\r\n\n"
			 "\t\tNote: For DSLP and TIMER, optional [max] or [min,max] set wake time\r\n"
			 "\t\tNote: lock_id is PMU_DEVICE(0~31) in ameba_pmu.h, id >= PMU_MAX is free for test\r\n"
			 "\t\tNote: ALL covers every lock bit and ignores lock owner, test only\r\n");
}

/****************************************************************
AT command process:
    AT+TICKPS
    R[,lock_id|ALL]: release wakelock, default PMU_OS
    A[,lock_id|ALL]: acquire wakelock, default PMU_OS
    TYPE: GC OR PG
****************************************************************/
void at_tickps(u16 argc, char **argv)
{
	int err = RTK_SUCCESS;

	if (argc < 2) {
		RTK_LOGS(NOTAG, RTK_LOG_WARN, "[TICKPS] Error parameters\r\n");
		err = RTK_FAIL;
		goto exit;
	}

	if ((_strcmp((const char *)argv[1], "R") == 0) || (_strcmp((const char *)argv[1], "A") == 0)) {
		/* wakelock is a 32bit bitmap, ALL covers every bit so no lock id is needed */
		u32 lock_id, first = PMU_OS, last = PMU_OS;

		if (argc >= 3) {
			if (_strcmp((const char *)argv[2], "ALL") == 0) {
				/* Test only, there is no lock owner tracking: A,ALL overwrites which bits
				   were held, and R,ALL also drops the bits held by wifi/bt/other core, so
				   this core may sleep earlier than those owners expect. */
				first = 0;
				last = 31;
			} else {
				char *endptr;
				first = _strtoul((const char *)(argv[2]), &endptr, 10);
				/* reject empty and non-numeric input, they would silently mean lock id 0 */
				if (endptr == argv[2] || *endptr != '\0' || first > 31) {
					RTK_LOGS(NOTAG, RTK_LOG_WARN, "[TICKPS] lock_id 0~31 or ALL\r\n");
					err = RTK_FAIL;
					goto exit;
				}
				last = first;
			}
		}

		for (lock_id = first; lock_id <= last; lock_id++) {
			if (argv[1][0] == 'A') {
				pmu_acquire_wakelock(lock_id);
			} else {
				pmu_release_wakelock(lock_id);
			}
		}

		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "lockbit:%x \r\n", pmu_get_wakelock_status());
	}

	if (_strcmp((const char *)argv[1], "DSLP") == 0) {
		if (argc >= 3 && argc <= 4) {
			/*unit: ms*/
			u32 min_time = PMU_SLEEP_FOREVER, max_time = PMU_SLEEP_FOREVER;
			/*unit: ms*/
			if (argc >= 4) {
				min_time =  _strtoul((const char *)(argv[2]), (char **)NULL, 10);
				max_time =  _strtoul((const char *)(argv[3]), (char **)NULL, 10);
			} else {
				max_time =  _strtoul((const char *)(argv[2]), (char **)NULL, 10);
			}
			pmu_set_sleep_time_range(min_time, max_time);
		}

		pmu_release_wakelock(PMU_OS);
		pmu_release_deepwakelock(PMU_OS);
	}

	if (_strcmp((const char *)argv[1], "TYPE") == 0) {
		if (argc < 3) {
			RTK_LOGS(NOTAG, RTK_LOG_WARN, "[TICKPS] Error parameters\r\n");
			err = RTK_FAIL;
			goto exit;
		}

		if (_strcmp((const char *)argv[2], "PG") == 0) {
			pmu_set_sleep_type(SLEEP_PG);
		} else if (_strcmp((const char *)argv[2], "CG") == 0) {
			pmu_set_sleep_type(SLEEP_CG);
		} else {
			pmu_set_sleep_type(SLEEP_PG);
		}
	}

	if (_strcmp((char *)argv[1], "TIMER") == 0) {
		if (argc >= 3 && argc <= 4) {
			/*unit: ms*/
			u32 min_time = PMU_SLEEP_FOREVER, max_time = PMU_SLEEP_FOREVER;
			/*unit: ms*/
			if (argc >= 4) {
				min_time =  _strtoul((const char *)(argv[2]), (char **)NULL, 10);
				max_time =  _strtoul((const char *)(argv[3]), (char **)NULL, 10);
			} else {
				max_time =  _strtoul((const char *)(argv[2]), (char **)NULL, 10);
			}
			pmu_set_sleep_time_range(min_time, max_time);
		}

		pmu_release_wakelock(PMU_OS);
	}

	if (_strcmp((const char *)argv[1], "GET") == 0) {
		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "lockbit:%x \r\n", pmu_get_wakelock_status());
		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "dslp_lockbit:%x \r\n", pmu_get_deepwakelock_status());
	}

exit:
	if (err != RTK_SUCCESS) {
		at_tickps_help();
	}
}
#endif /* CONFIG_MP_SHRINK */

/****************************************************************
AT command process:
    AT+STATE
    [+STATE]: OK
    Show the task list, and heap state.
****************************************************************/
extern u32 total_heap_size;
void at_state(u16 argc, char **argv)
{
	UNUSED(argc);
	UNUSED(argv);
#if defined(configUSE_TRACE_FACILITY) && (configUSE_TRACE_FACILITY == 1) && (configUSE_STATS_FORMATTING_FUNCTIONS == 1) && (configGENERATE_RUN_TIME_STATS == 1)
	{
		/* Indexed by eTaskState, same characters vTaskList() uses (tskRUNNING_CHAR and friends). */
		static const char task_state_char[] = {'X', 'R', 'B', 'S', 'D'};
		char name_col[configMAX_TASK_NAME_LEN];
		TaskStatus_t *status;
		u32 task_n, filled, n, i;

		task_n = uxTaskGetNumberOfTasks();
		status = (TaskStatus_t *)rtos_mem_malloc(task_n * sizeof(TaskStatus_t));
		filled = (status != NULL) ? uxTaskGetSystemState(status, task_n, NULL) : 0;
		if (status == NULL) {
			at_printf("Task List: alloc failed\r\n");
		} else {
			/* Stat: X-Running R-Ready B-Blocked S-Suspended D-Deleted. Stk: created stack size, HWM: smallest free stack
			 * ever seen, both in words. Columns are tab-separated, so they only line up while each field fits its tab
			 * cell: expect a shifted row where a value is wide (e.g. a 4-digit Stk under a 4-column tab). */
			for (i = 0; i < (u32)(configMAX_TASK_NAME_LEN - 1); i++) {
				name_col[i] = (i < 4) ? "Name"[i] : ' ';
			}
			name_col[i] = '\0';
			at_printf("Task List: \r\n%s\tStat\tPri\tStk\tHWM\tNum\r\n", name_col);

			for (n = 0; n < filled; n++) {
				const char *name = status[n].pcTaskName;

				/* Pad to the same width vTaskList() uses, so the Name column stays fixed. */
				for (i = 0; i < (u32)(configMAX_TASK_NAME_LEN - 1) && name[i] != '\0'; i++) {
					name_col[i] = name[i];
				}
				for (; i < (u32)(configMAX_TASK_NAME_LEN - 1); i++) {
					name_col[i] = ' ';
				}
				name_col[i] = '\0';

				at_printf("%s\t%c\t%u\t%u\t%u\t%u\r\n", name_col,
						  (status[n].eCurrentState < sizeof(task_state_char)) ? task_state_char[status[n].eCurrentState] : '?',
						  (unsigned int)status[n].uxCurrentPriority,
						  (unsigned int)rtos_task_stack_size_get((rtos_task_t)status[n].xHandle),
						  (unsigned int)status[n].usStackHighWaterMark,
						  (unsigned int)status[n].xTaskNumber);
			}
			at_printf("\r\n");
			rtos_mem_free(status);
		}
	}
#endif

	at_printf("HeapStats: \r\n");
	at_printf("Total Heap:\t%u\r\n", total_heap_size);
	at_printf("Heap Free Now:\t%u\r\n", (unsigned int)xPortGetFreeHeapSize());
	at_printf("Heap Used Now:\t%u\r\n", total_heap_size - (unsigned int)xPortGetFreeHeapSize());
	at_printf("Heap Used Max:\t%u\r\n", total_heap_size - (unsigned int)xPortGetMinimumEverFreeHeapSize());

	at_printf(ATCMD_OK_END_STR);
}

#ifdef CONFIG_OTA_ENABLED
#ifndef CONFIG_AMEBAD
u8 ota_get_cur_index(u8 img_id);
static AuthHeader_TypeDef cert[2];
static s64 ver[2] = {0};  //32-bit full version
static u32 ota_region[3][2] = {0};
static const u32 image_pattern[2] = {
	APP_IMAGE_PATTERN_1, APP_IMAGE_PATTERN_2,
};

static u8 at_get_ota_version(void)
{
	u16 MajorVer[2] = {0}; //16-bit major
	u16 MinorVer[2] = {0}; //16-bit minor
	u32 Vertemp;
	u8 ImgIndex, i;

	flash_get_layout_info(IMG_APP_OTA1, &ota_region[IMG_CERT][0], NULL);
	flash_get_layout_info(IMG_APP_OTA2, &ota_region[IMG_CERT][1], NULL);

	ota_region[IMG_IMG2][0] = ota_region[IMG_CERT][0] + 0x1000;
	ota_region[IMG_IMG2][1] = ota_region[IMG_CERT][1] + 0x1000;

	for (i = 0; i < 2; i++) {
		_memcpy((void *)&cert[i], (void *)ota_region[IMG_CERT][i], sizeof(AuthHeader_TypeDef));

		if (_memcmp(cert[i].Pattern, image_pattern, sizeof(image_pattern)) == 0) {
			MajorVer[i] = (u16)cert[i].MajorKeyVer;
			MinorVer[i] = (u16)cert[i].MinorKeyVer;
			Vertemp = (MajorVer[i] << 16) | MinorVer[i]; // get 32-bit full version number
			ver[i] = (s64)Vertemp;
		} else {
			ver[i] = -1;
		}
	}

	ImgIndex = ota_get_cur_index(1);

	return ImgIndex;
}
#endif
#endif

/****************************************************************
AT command process:
    AT+GMR
    +GMR:<at-version>,<sdk-version>(<compile_time>)
    [+GMR]: OK
****************************************************************/
void at_gmr(u16 argc, char **argv)
{
	UNUSED(argc);
	UNUSED(argv);
	u32 chip_info = 0;

	at_printf("AMEBA-RTOS SDK VERSION: %d.%d.%d\r\n", AMEBA_RTOS_VERSION_MAJOR, AMEBA_RTOS_VERSION_MINOR, AMEBA_RTOS_VERSION_PATCH);
	at_printf("ATCMD VERSION: %d.%d.%d\r\n", ATCMD_VERSION, ATCMD_SUBVERSION, ATCMD_REVISION);

#ifdef CONFIG_OTA_ENABLED
#ifndef CONFIG_AMEBAD
	u8 image_id = at_get_ota_version();
	u32 version = (u32)(ver[image_id] & 0xFFFFFFFF);
	at_printf("IMAGE VERSION: %d.%d\r\n", ((version >> 16) & 0xFFFF), (version & 0xFFFF));
#endif
#endif

	chip_info = ChipInfo_GetSocName_ToBuf();
	at_printf("%x \r\n", chip_info);

	at_printf("COMPILE TIME: %s\r\n", RTL_FW_COMPILE_TIME);
	at_printf("COMPILE USER: %s@%s\r\n", RTL_FW_COMPILE_BY, RTL_FW_COMPILE_HOST);
	at_printf("COMPILE ENV : %s\r\n", RTL_FW_COMPILER);

	at_printf(ATCMD_OK_END_STR);
}

ATCMD_TABLE_DATA_SECTION
const log_item_t at_sys_common_items[] = {
	{"+RREG", at_rreg},
	{"+WREG", at_wreg},
	{"+RST", at_rst},
	{"+LOG", at_log},
#ifndef CONFIG_MP_SHRINK
	{"+TICKPS", at_tickps},
#endif
	{"+STATE", at_state},
#if (defined CONFIG_WHC_HOST) || (defined CONFIG_WHC_NONE)
	{"+GMR", at_gmr},
#endif
#if !defined(CONFIG_INIC_NO_FLASH) && !defined(CONFIG_MP_SHRINK)
#if (configGENERATE_RUN_TIME_STATS == 1)
	{"+CPULOAD", at_cpuload},
#endif
#endif
};

void print_system_common_at(void)
{
	int index;
	int cmd_len = 0;

	cmd_len = sizeof(at_sys_common_items) / sizeof(at_sys_common_items[0]);
	for (index = 0; index < cmd_len; index++) {
		at_printf("AT%s\r\n", at_sys_common_items[index].log_cmd);
	}
}
