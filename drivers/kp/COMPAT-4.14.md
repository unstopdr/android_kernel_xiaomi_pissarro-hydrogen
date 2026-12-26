# KernelPatch 4.14 能力回退矩阵（builtin, CONFIG_KERNELPATCH=y）

KernelPatch 的许多能力在高层内核（GKI 5.10+/6.x）上依赖特定符号或行为；
在 4.14 上这些依赖缺失或不同，KP 上游已内置运行时回退，本树再叠加
compat patch + kp_compat.h 补齐 4.14 特有的几处。本文档记录每个能力点
在 4.14 上的实际回退路径，便于升级 KP 或换内核时核对。

符号存在性用 llvm-nm 对 build/out_new/vmlinux 核实（2026-12-26，KP 0.14.0）。

## 1. hook / KPM 可执行内存分配

| 分配器 | 4.14 | 说明 |
|---|---|---|
| module_alloc | ✅ T | 4.14 首选；KP 用它分配 hook trampoline / KPM 镜像 |
| module_memfree | ✅ W (weak) | 存在；释放用 |
| execmem_alloc | ❌ | 6.10+ 才替换 module_alloc；4.14 走不到 |
| execmem_free | ❌ | 同上 |
| set_memory_x / set_memory_nx | ✅ | module_alloc 返回 NX 页时改可执行 |
| flush_icache_all | ✅ | |
| vmalloc | ✅ | 最终兜底（module_alloc/execmem 都缺时）|

回退链（kp_hook_exec_alloc / kp_malloc_exec）：
module_alloc → execmem_alloc → vmalloc，配 set_memory_x 改可执行。
4.14 命中第一级 module_alloc，无需回退。

## 2. SELinux（su translabel）

| 依赖 | 4.14 | 说明 |
|---|---|---|
| selinux_blob_sizes | ✅ D | cred blob 里 selinux 段偏移（lbs_cred）|
| security_secctx_to_secid | ✅ T | context 字符串 → sid |
| task_security_struct.sid | 偏移 4 | 4.14 无 RANDSTRUCT，osid(0)/sid(4) 固定 |

行为（accctl.c commit_su）：
- translabel 成功 → 用 u:r:magisk:s0（全 allow domain）
- translabel 失败（blob_sizes 缺 / secid 解析失败）→ **回退 kernel cred**
  （prepare_kernel_cred，u:r:kernel:s0）
4.14 符号齐 + 无 RANDSTRUCT，translabel 正常；回退逻辑作为兜底保留。

注意：selinux_hide（kernel/patch/，kpimg 侧）在带 CFI thunk 的内核
（4.19+）上无法 inline hook（FolkPatch issue #249，-4092 HOOK_BAD_RELO），
维护者确认该场景应改用 KPM 方案。**4.14 无 CFI**（无 CONFIG_CFI_CLANG），
且 selinux_hide 不在 builtin（lkm/）编译范围内，故本树不涉及该问题。

## 3. CFI bypass（kp_bypass_kcfi）

| 符号 | 4.14 |
|---|---|
| find_check_fn | ❌ |
| report_cfi_failure | ❌ |
| __cfi_slowpath_diag / __cfi_slowpath | ❌ |

4.14 无 CFI，三个符号全缺 → kp_bypass_kcfi 走 "not found" 警告分支，
安全跳过（返回 0，不阻塞 init）。这是正确的自动回退。

## 4. 4.14 特有兼容点（compat patch + kp_compat.h 补齐）

| 点 | 问题 | 处理 |
|---|---|---|
| task_stack_page | 4.14 在 sched/task_stack.h，KP 源码没 include | kp_compat.h 按 CONFIG_THREAD_INFO_IN_TASK include 或 fallback |
| dir_context.actor | 4.14 是 const 成员，不可赋值 | compat patch: cast away const |
| THIS_MODULE | builtin 下为 NULL | compat patch: secpass kp_target_in_module 加 NULL guard |
| kernelpatch_exit | builtin 下 module_init 不生成 initcall | compat patch: !MODULE 时提供 no-op exit；kernelpatch_builtin.c 提供 device_initcall |
| compat_uptr_t | CONFIG_COMPAT 未设时 filter.h 引用未定义 | kp_compat.h 提供 fallback |
| find_get_task_by_vpid | 4.14 无；find_task_by_vpid 未导出 | kp_compat.h: find_vpid + get_pid_task |
| __pte_to_phys | arm64 5.0+ 才有 | kp_compat.h: pte_pfn << PAGE_SHIFT |
| copy_to_kernel_nofault | 5.3+ 改名 | kp_compat.h: probe_kernel_write |
| MODULE_IMPORT_NS | 5.4+ 才有 | kp_compat.h: 吞掉 |
| TWA_SIGNAL / task_work_notify_mode | 5.6+ 才有 | kp_compat.h: 定义枚举（4.14 参数是 bool）|
| PTE_GP | BTI 位，4.14 无 BTI | kp_compat.h: = 0 |

## 5. KPM 加载器

- kp_kpm_init 依赖：module_alloc（✅）、init_mm（✅）、set_memory_x/nx（✅）、
  flush_icache_all（✅）、kallsyms_on_each_symbol（✅）、module_memfree（✅ weak）
- reloc 用标准 R_AARCH64_* 重定位类型，4.14 工具链支持
- 4.14 上 KPM 可用（issue #249 推荐的 selinux_hide 替代方案即 KPM）

## 维护提示

升级 KP 子模块后：
1. ./drivers/kp-prep.sh 重新同步 + 打 compat patch
2. 若 patch 不再 apply，说明上游改了这几处，需重新核对上表
3. 用 llvm-nm 重新核对本矩阵的符号存在性（内核配置变化会影响）
