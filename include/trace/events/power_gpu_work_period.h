/* SPDX-License-Identifier: GPL-2.0 */
/*
 * GPU work period trace points
 *
 * Backport of the upstream "power/gpu_work_period" tracepoint. Reported once
 * per work period (ns) accumulated by a GPU, keyed by gpu_id, so that the
 * GPU work/stall accounting done in userspace (gpuservice/gpuwork) can be
 * driven from the kernel trace ring buffer instead of vendor hooks.
 */

#undef TRACE_SYSTEM
#define TRACE_SYSTEM power

#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE power_gpu_work_period

#if !defined(_TRACE_POWER_GPU_WORK_PERIOD_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_POWER_GPU_WORK_PERIOD_H

#include <linux/tracepoint.h>

/*
 * Upstream-compatible class: trace_gpu_work_period(gpu_id, work_period)
 */
DECLARE_EVENT_CLASS(gpu_work_period,

	TP_PROTO(u32 gpu_id, u64 work_period),

	TP_ARGS(gpu_id, work_period),

	TP_STRUCT__entry(
		__field(	u32,		gpu_id		)
		__field(	u64,		work_period	)
	),

	TP_fast_assign(
		__entry->gpu_id = gpu_id;
		__entry->work_period = work_period;
	),

	TP_printk("gpu_id=%u work_period=%llu ns",
		  __entry->gpu_id, __entry->work_period)
);

DEFINE_EVENT(gpu_work_period, gpu_work_period,

	TP_PROTO(u32 gpu_id, u64 work_period),

	TP_ARGS(gpu_id, work_period)
);

/*
 * Explicitly named variant, addressable as "power:power_gpu_work_period".
 */
TRACE_EVENT(power_gpu_work_period,

	TP_PROTO(u32 gpu_id, u64 work_period),

	TP_ARGS(gpu_id, work_period),

	TP_STRUCT__entry(
		__field(	u32,		gpu_id		)
		__field(	u64,		work_period	)
	),

	TP_fast_assign(
		__entry->gpu_id = gpu_id;
		__entry->work_period = work_period;
	),

	TP_printk("gpu_id=%u work_period=%llu ns",
		  __entry->gpu_id, __entry->work_period)
);

#endif /* _TRACE_POWER_GPU_WORK_PERIOD_H */

/* This part must be outside protection */
#include <trace/define_trace.h>
