/* SPDX-License-Identifier: GPL-2.0 */
/*
 * GPU frequency trace points
 *
 * Backport of the upstream "power/gpu_frequency" tracepoint to the
 * MTK 4.14 tree. The Mali kbase driver already carries
 *
 *     #ifdef CONFIG_TRACE_POWER_GPU_FREQUENCY
 *     #include <trace/events/power_gpu_frequency.h>
 *     ...
 *     trace_gpu_frequency(new_rate_khz, clk_index);
 *
 * so the event class layout below matches ARM's driver copy
 * (mali_power_gpu_frequency_trace.h) byte for byte in argument order.
 */

#undef TRACE_SYSTEM
#define TRACE_SYSTEM power

#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE power_gpu_frequency

#if !defined(_TRACE_POWER_GPU_FREQUENCY_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_POWER_GPU_FREQUENCY_H

#include <linux/tracepoint.h>

/*
 * The classic power/gpu_frequency event, as consumed by the in-tree Mali
 * driver via trace_gpu_frequency(frequency, gpu_id).
 */
DECLARE_EVENT_CLASS(gpu,

	TP_PROTO(u32 state, u32 gpu_id),

	TP_ARGS(state, gpu_id),

	TP_STRUCT__entry(
		__field(	u32,		state		)
		__field(	u32,		gpu_id		)
	),

	TP_fast_assign(
		__entry->state = state;
		__entry->gpu_id = gpu_id;
	),

	TP_printk("state=%lu gpu_id=%lu", (unsigned long)__entry->state,
		  (unsigned long)__entry->gpu_id)
);

DEFINE_EVENT(gpu, gpu_frequency,

	TP_PROTO(u32 frequency, u32 gpu_id),

	TP_ARGS(frequency, gpu_id)
);

/*
 * Explicitly named variant, so userspace can also address the event as
 * "power:power_gpu_frequency" with a non-ambiguous field name.
 */
TRACE_EVENT(power_gpu_frequency,

	TP_PROTO(u32 gpu_id, u32 frequency),

	TP_ARGS(gpu_id, frequency),

	TP_STRUCT__entry(
		__field(	u32,		gpu_id		)
		__field(	u32,		frequency	)
	),

	TP_fast_assign(
		__entry->gpu_id = gpu_id;
		__entry->frequency = frequency;
	),

	TP_printk("%u Hz", __entry->frequency)
);

#endif /* _TRACE_POWER_GPU_FREQUENCY_H */

/* This part must be outside protection */
#include <trace/define_trace.h>
