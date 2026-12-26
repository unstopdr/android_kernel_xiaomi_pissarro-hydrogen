// SPDX-License-Identifier: GPL-2.0
/*
 * Tracepoint definition for power/gpu_frequency.
 *
 * Must stay separate from power-traces.c: a single translation unit can only
 * create the tracepoints of one TRACE_SYSTEM header set, and power-traces.c
 * already does that for <trace/events/power.h>.
 */

#define CREATE_TRACE_POINTS
#include <trace/events/power_gpu_frequency.h>

EXPORT_TRACEPOINT_SYMBOL_GPL(power_gpu_frequency);
