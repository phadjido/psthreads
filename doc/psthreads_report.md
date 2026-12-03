# A Runtime Library for Lightweight Process-Scope Threads

**P. E. Hadjidoukas and V. V. Dimakopoulos**  
Parallel Processing Group, Department of Computer Science  
University of Ioannina, Ioannina 45110, Greece

Original technical report: **PPG-CS-UOI-280907 (2007)**  
Updated Markdown edition: **December 2026**  
Source repository: [phadjido/psthreads](https://github.com/phadjido/psthreads)

> **About this edition.** This document is a revised, rather than verbatim, Markdown edition of the [original technical report](https://github.com/phadjido/psthreads/blob/b01667a678b8369a53bc918fb26ee2677832e5f2/doc/psthreads_report.pdf). It retains its organization, authorship, design, historical experiments and references, while updating implementation details and the programming interface against repository revision [`b01667a`](https://github.com/phadjido/psthreads/commit/b01667a678b8369a53bc918fb26ee2677832e5f2) (`psthread_waitall must always be called`). Figures 1 and 3 have been redrawn as Mermaid diagrams. Historical measurements have not been repeated; modern platform support and correctness still require testing. The source headers remain authoritative for API declarations.

## Abstract

PSthreads and UthLib constitute an open-source software package implementing a two-level threading model. UthLib (Underlying Threads Library) provides the basic primitives for managing non-preemptive user-level threads, including creation, context switching, reinitialization and recycling. The PSthreads (Process-Scope Threads) library builds on UthLib and implements a hybrid threading model in which user-level threads are scheduled on a set of virtual processors represented by POSIX kernel threads. The combination enables low-overhead thread management, explicit hierarchical synchronization, dynamic scheduling, work stealing and efficient support for nested parallelism.

A distinguishing feature of PSthreads is the separation of thread creation from scheduling and the lazy allocation of execution contexts. The library also supports automatic and application-controlled descriptor recycling. The current implementation retains its portable design while incorporating improvements to configuration, memory allocation, synchronization and support for modern compilers, including an MCSC context-switch configuration for Apple Silicon macOS.

## 1. Introduction

Kernel-level threads are generally less expensive than traditional processes, but operations on them can still incur considerably higher overhead than operations on lightweight user-level threads. In an application using user-level threads, thread management and scheduling are performed in user space. This allows the functionality and scheduling policy to be adapted to the application, while avoiding kernel intervention for ordinary user-level context switches [2, 4].

A user-level thread library running on a single kernel thread cannot by itself exploit multiple physical processors. A two-level model combines the efficiency of user-level threads with the parallel execution capabilities of kernel threads. A relatively small number of kernel threads act as virtual processors (VPs), while a potentially much larger number of user-level threads represent the parallel work of the application.

The software package consists of two libraries:

- **UthLib:** a portable core providing non-preemptive user-level thread primitives. It can be used to implement different user-level schedulers and two-level threading systems on top of POSIX Threads.
- **PSthreads:** a runtime implementing a two-level threading model and a Pthreads-like interface with explicit task creation, dispatch and hierarchical synchronization.

The original motivation included efficient support for nested parallelism in the OMPi OpenMP compiler. PSthreads is also applicable to standalone multithreaded applications and other task-parallel runtime systems.

The original report describes the package as distributed under the GNU General Public License (GPL), version 2 or later, and describes UthLib's State Threads heritage under MPL 1.1 or GPL v2 or later. Consult the license notices in the repository and the respective source files for the terms applicable to each component. The original project web page was associated with OMPi at the University of Ioannina; the repository linked above is the location of the updated source.

## 2. Design

A common Autotools-based configuration and build system is used for UthLib and PSthreads. Options control the maximum number of virtual processors, the synchronization mechanism, thread recycling, cache-line size, context switching, self-identification, stack allocation and scheduling policies. Some options apply to both libraries and others are specific to one layer.

```mermaid
flowchart TD
    APP[Multithreaded application] --> PS[PSthreads library]
    OAPP[OpenMP application] --> ORT[OpenMP runtime library]
    ORT --> PS
    PS --> UTH[UthLib library]
    PS --> L[locks.h / queues.h]
    UTH --> L
    UTH --> MD[Machine-dependent context management]
    MD --> SJLJ[setjmp / longjmp]
    MD --> MCSC[getcontext / makecontext / swapcontext / setcontext]
    MD --> PTH[POSIX-thread emulation]
```

*Figure 1. General design of the software package (redrawn from the original report).*

At the lower level, UthLib implements the necessary primitives for thread management. The machine-dependent portion primarily concerns context initialization and switching. UthLib may recycle underlying threads and their stacks using global or per-VP queues.

The synchronization and queue-management mechanisms are implemented in shared headers, including `locks.h` and `queues.h`. PSthreads uses these mechanisms and the UthLib API to implement scheduling, thread management and synchronization. Applications normally use `psthread.h`; developers of alternative runtimes may use `uth.h` directly.

## 3. UthLib

UthLib (Underlying Threads Library) provides the primary primitives for managing portable non-preemptive user-level threads. It is not a standalone scheduler: it assumes the presence of a POSIX Threads library and leaves scheduling policy and higher-level synchronization to its caller.

The library was originally implemented in part from a minimal, modified version of the State Threads library [7]. State Threads is a user-level threading library designed for scalable network applications. It combines a thread-oriented programming model with the efficiency of event-driven processing, and derives from the Netscape Portable Runtime (NSPR) library [5]. The State Threads design historically targets a multiprocess rather than a multithreaded environment. UthLib adapts relevant low-level mechanisms to a two-level threading model with multiple kernel threads.

### 3.1. Implementation issues

#### Virtual processors and self-identification

A virtual processor is a kernel thread registered with UthLib. VPs are identified by integers in the range `0` to `MAX_VPS - 1`. UthLib maintains per-VP runtime data and associates each registered kernel thread with an underlying thread descriptor representing its initial execution context.

The original implementation discussed identifying a VP by searching an array of `pthread_t` identifiers. The current implementation also uses POSIX thread-specific data (TSD) for storing the VP identifier and provides configurable thread self-identification mechanisms:

| Method | Configuration | Description |
| --- | --- | --- |
| VP-based | `--with-si=vpid` | Uses the VP identifier and per-VP current-thread information; the default. |
| TSD-based | `--with-si=tsd` | Uses POSIX thread-specific data for the current underlying thread. |
| Stack-based | `--with-si=stack` | Derives the underlying thread descriptor from the stack address and fixed stack layout. |

When a caller already knows the current VP, the extended interface (`uth_switchto_ex`, `uth_self_ex`, `uth_getarg_ex`) avoids redundant VP identification. This is particularly useful in a scheduler's critical path.

#### Stack allocation and alignment

Ordinarily, UthLib allocates equally sized stacks, simplifying thread recycling. The size is set at initialization by `uth_init()`. A value of zero selects the configured default. The current default and minimum allocation sizes are both 128 KiB (`UTH_DEFAULT_STACK_SIZE` and `UTH_MIN_STACK_SIZE`); the requested size is rounded up to a page boundary before validation. Stack-based self-identification additionally requires the normalized stack size to be a power of two.

The allocation contains both the underlying thread descriptor and its execution stack. The descriptor embeds the stack metadata and the saved context; thus a single allocation can represent a complete underlying thread. The actual usable execution stack is smaller than the allocation, because descriptor storage and alignment padding occupy part of it.

```text
Higher addresses (for a downward-growing stack)
+------------------------------------+  stack allocation end
| uth_t: descriptor + saved context  |
+------------------------------------+
| Alignment padding                  |
+------------------------------------+  initial stack pointer
|                                    |
|          Execution stack           |
|                                    |
|                 |                  |
|                 v                  |
+------------------------------------+  allocation base
Lower addresses
```

The execution stack is page-aligned by default; `--enable-stackalign64` selects the alternative 64-byte alignment path. Ordinary stacks are allocated using heap memory by default. `--enable-mmap` selects the memory-mapping implementation on supported systems. The allocation metadata records its origin so that the matching deallocation operation (`free` or `munmap`) is used.

#### Externally allocated stacks

The extended creation routine `uth_create_sp()` accepts caller-allocated stack memory. The following conditions apply:

- The memory must be large enough for the descriptor and execution stack, with at least `UTH_MIN_STACK_SIZE` bytes.
- The allocation and size must preserve the alignment requirements of the underlying thread descriptor. Debug builds check these using the portable `UTH_ALIGNOF` macro. Aligning the execution stack pointer alone does not align the descriptor.
- In stack-based self-identification mode, the allocation size must equal the configured stack size and its base must be aligned to that size. The implementation always checks these conditions.
- The pointer must be suitable for `free()`. Upon successful creation, ownership is transferred to UthLib. The caller must not free that allocation again. If creation returns `NULL` before ownership is transferred, the caller retains ownership.

Externally supplied stacks are freed by `uth_delete()` rather than added to the ordinary underlying-thread recycling pool. This avoids mixing externally supplied stack sizes or layouts with the fixed-size allocations used for ordinary recycling.

#### Thread recycling and synchronization

The underlying thread recycling mechanism can be disabled or can maintain either a global pool or per-VP pools of unused thread descriptors and stacks. A subsequent `uth_create()` can reinitialize a recycled underlying thread rather than allocate a new stack. The thread and stack metadata are managed together.

Global recycling needs synchronization among VPs. Local recycling avoids this synchronization when only the owning VP accesses its local pool. A thread or context must not be deleted while it is still executing.

#### Thread context

The platform-dependent part of UthLib is concentrated in context management. The context is stored within the underlying thread descriptor. The original report describes two principal methods:

**SJLJ (`setjmp`/`longjmp`).** The context is represented by a `jmp_buf`. Historically, initialization of a new thread was achieved by setting its program counter and stack pointer within this structure, using machine-specific knowledge. NSPR and the State Threads library provide examples of such mechanisms. On some architectures, assembly implementations of the context-saving and restoring operations are available. The technique is inherently dependent on ABI, compiler and C-library implementation details. An old `jmp_buf` layout must not be assumed valid on a modern platform.

**MCSC (`makecontext`/`swapcontext`).** The context is represented by `ucontext_t`. The implementation uses `getcontext`, `makecontext`, `swapcontext` and `setcontext` to create, save and restore contexts. This method avoids direct manipulation of opaque `jmp_buf` internals. The original work also included a Windows implementation of UNIX ucontext operations using Win32 context routines [3]. These historical interfaces and implementations are not a guarantee of availability on every current OS.

The current configuration selects MCSC by default for Apple Silicon Darwin hosts (`aarch64-apple-darwin*` and `arm64-apple-darwin*`) and supplies the required feature-test macros. SJLJ remains the default on other hosts unless the user selects a different method. The native ARM64 context-switch backend discussed as a possible optimization is not implemented in the reviewed revision.

The optional POSIX-thread emulation backend (`--enable-uth2pth`) implements the underlying-thread model using POSIX threads and condition variables. Its intended use is portability or comparison with the lightweight implementations, not efficient fine-grained execution. This legacy backend needs independent validation against the current public API.

### 3.2. UthLib configuration options

Common options include:

| Option | Current default / behavior |
| --- | --- |
| Maximum VPs | `--with-maxvps=N`; `configure` defaults to 16. The fallback in `uth_opt.h` is 64 when no build-time `MAX_VPS` is provided. |
| Stack size | `uth_init(0)` selects 128 KiB. A nonzero size is rounded and validated against the minimum. |
| Thread recycling | `--with-recycling=local`, `global` or `none`; default `local`. |
| Synchronization | `--with-sync=mutex`, `mutex_try`, `spin` or `spin_try`; default `mutex_try`. Spinlocks depend on platform availability. |
| Cache-line size | `--with-cachelinesize=N`; otherwise detected or chosen by the configuration script. |

UthLib-specific options include context-switch method, self-identification, stack alignment, heap or mapped stack allocation, assembly SJLJ and POSIX-thread emulation. Section 5 gives the detailed configuration reference.

### 3.3. Programming interface

The public UthLib interface is exported through `uth.h`. The type `uth_t` is an opaque handle. It is distinct from the private descriptor type used by the implementation. Applications should not access descriptor fields directly.

```c
#include <uth.h>
```

#### Primary interface

| Routine | Description |
| --- | --- |
| `int uth_init(int stacksize)` | Initializes the library and sets the stack size. Call once before registering VPs. Returns zero on success or an error code (e.g. `EINVAL`). |
| `uth_t uth_vp_init(int vp, void *arg)` | Registers the current kernel thread as VP `vp` and returns its initial underlying-thread handle, or `NULL` on failure. `uth_init()` must already have succeeded. The current native backend initializes the descriptor argument to `NULL`; use `uth_setarg()` to associate application data. |
| `int uth_get_vpid(void)` | Identifies the current VP. |
| `uth_t uth_create(void (*start)(void *), void *arg)` | Creates or reuses an underlying thread for `start(arg)`; returns a handle or `NULL`. It does not schedule the thread. |
| `uth_t uth_create_sp(void (*start)(void *), void *arg, int stacksize, char *vaddr)` | Creates a thread in externally allocated memory, transferring ownership on success. See Section 3.1. |
| `void uth_reinit(uth_t thread, void (*start)(void *), void *arg)` | Reinitializes an existing underlying context to execute a new routine. The caller is responsible for ensuring that reinitialization is safe. |
| `void uth_delete(uth_t thread)` | Deletes or recycles an underlying thread that is no longer executing. |
| `void uth_switchto(uth_t old, uth_t new)` | Switches to the new context, optionally saving the previous one. A `NULL` old handle requests restoration without saving the outgoing context. |
| `uth_t uth_self(void)` | Returns the current underlying-thread handle. |
| `void *uth_getarg(uth_t thread)` | Retrieves the argument associated with a thread. |
| `void uth_setarg(uth_t thread, void *arg)` | Associates an argument with a thread. |

UthLib is a low-level mechanism: the caller must arrange an explicit transfer of execution when an underlying thread has finished its work. It should not simply return from an underlying start function expecting an automatic scheduler or join operation. PSthreads provides its own driver routine to implement normal termination.

#### Extended interface

| Routine | Description |
| --- | --- |
| `void uth_switchto_ex(int vp, uth_t old, uth_t new)` | Switches contexts on the specified current VP, avoiding redundant identification. |
| `uth_t uth_self_ex(int vp)` | Returns the current underlying-thread handle for the specified VP. |
| `void *uth_getarg_ex(int vp)` | Returns the current underlying thread's argument for that VP. |
| `int uth_get_vpid_tsd(void)` | Obtains the VP identifier using thread-specific data. |
| `int uth_get_stacksize(void)` | Returns the configured stack allocation size. |

The `_ex` routines assume that the caller supplies the correct VP and obeys the required synchronization rules. They are primarily intended for runtime implementations.

#### Auxiliary routines

- `double uth_gettime(void)`: returns time in seconds. The reviewed POSIX implementation uses `gettimeofday()` and is therefore a wall-clock timer rather than a monotonic timer.
- `void uth_vp_sleep(int ms)`: suspends the current kernel thread for the given number of milliseconds; on POSIX systems, interrupted sleeps are restarted with the remaining duration.
- `unsigned long uth_vp_self(void)`: returns a legacy numeric representation of the current native thread identifier.
- `uth_info()`, `uth_stats()` and `uth_self_identification_method()`: report runtime information and, where enabled, statistics.

The public header includes C++ linkage guards so that C++ applications can link against the C implementation.

### 3.4. Validation

The original report validates the feasibility of a two-level thread model by executing the same set of underlying threads on two different VPs in succession. VP 0 creates the underlying threads and transfers control from one thread to the next until it returns to the initial context. VP 1 subsequently resumes the same threads. Each thread retains its local state across the context switch and migration, while a global counter records the number of executions.

The following simplified, updated version of the original validation example retains that behavior. The maintained test is [`uth_tests/uth_test.c`](../uth_tests/uth_test.c).

```c
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <uth.h>

#define NTHREADS 2

static uth_t worker[NTHREADS];
static uth_t master[2];
static int visits;

static void run(void *arg)
{
    int id = (int)(intptr_t)arg;
    int local = 1;

    ++visits;
    uth_switchto_ex(0, worker[id],
        id + 1 == NTHREADS ? master[0] : worker[id + 1]);

    ++local;
    if (local != 2)
        abort();
    ++visits;

    /* No need to save a context that will not execute again. */
    uth_switchto_ex(1, NULL,
        id + 1 == NTHREADS ? master[1] : worker[id + 1]);
    abort();
}

static void *second_vp(void *arg)
{
    (void)arg;
    master[1] = uth_vp_init(1, NULL);
    if (master[1] == NULL)
        abort();

    uth_switchto_ex(1, master[1], worker[0]);
    return NULL;
}

int main(void)
{
    pthread_t vp;

    if (uth_init(0) != 0)
        return EXIT_FAILURE;
    master[0] = uth_vp_init(0, NULL);
    if (master[0] == NULL)
        return EXIT_FAILURE;

    for (int i = 0; i < NTHREADS; ++i) {
        worker[i] = uth_create(run, (void *)(intptr_t)i);
        if (worker[i] == NULL)
            abort();
    }

    uth_switchto_ex(0, master[0], worker[0]);

    if (pthread_create(&vp, NULL, second_vp, NULL) != 0)
        abort();
    if (pthread_join(vp, NULL) != 0)
        abort();

    for (int i = 0; i < NTHREADS; ++i)
        uth_delete(worker[i]);

    return visits == 2 * NTHREADS ? EXIT_SUCCESS : EXIT_FAILURE;
}
```

*Figure 2. UthLib context-switch and migration validation example, adapted from the original report. Context migration must be supported by the selected backend and platform.*

The original example produces output of the following form (addresses and native thread identifiers vary):

```text
master thread A starts
round one: arg 0 [local = 1 global = 1]
round one: arg 1 [local = 1 global = 2]
master thread A continues [global = 2]
master thread B starts
round two: arg 0 [local = 2 global = 3]
round two: arg 1 [local = 2 global = 4]
master thread B exits [global = 4]
master thread A exits
```

The following table reproduces the platforms reported as successfully tested in the original technical report. These are historical configurations, not the current support matrix.

| Operating system | Architecture | Compiler | Context-switch method |
| --- | --- | --- | --- |
| Cygwin (Win32) | x86 | GCC | SJLJ, MCSC |
| MinGW32 | x86 | GCC | SJLJ, MCSC |
| Linux 2.6 | x86, x86-64 | GCC, ICC | SJLJ, MCSC |
| Solaris 9 | SPARCv9 | GCC, CC | SJLJ, MCSC |
| IRIX 6.5 | MIPS | GCC, CC | SJLJ, MCSC |
| FreeBSD 6.2 | x86 | GCC | SJLJ, MCSC |

*Table 1. Historically tested platforms (2007).*

The current source includes portability changes for modern GCC/Clang, Linux and Apple Silicon macOS. Migration, synchronization, alternative allocation modes and all legacy backends must be tested separately; historical success cannot establish correctness on a newer ABI or a weakly ordered architecture.

### 3.5. Evaluation

The original report evaluates the pure user-level context-switch overhead using a ping-pong benchmark between two threads. The experimental platforms were:

| Machine | Processor(s) | Memory |
| --- | --- | --- |
| LAPTOP | Pentium M, 1600 MHz | 512 MB |
| ATLANTIS | 4 × Pentium III, 701 MHz | 1520 MB |
| IRO | Pentium 4, 2.40 GHz | 512 MB |
| GRID | 2 × AMD Opteron 248, 2210 MHz | 4 GB |
| ARTHUR | 4 × SPARCv9, 480 MHz | 3072 MB |
| ZEUS | 2 × SPARCv9, 1200 MHz | 8192 MB |
| SOCRATES | 4 × MIPS R12000, 360 MHz | 1536 MB |

The original results are given below in microseconds per context switch. `PTH` denotes the POSIX-thread emulation method. Rows with multiple ABI/compiler combinations in the original table have been expanded.

| Platform | Operating system | ABI (bits) | Compiler | SJLJ (µs) | MCSC (µs) | PTH (µs) |
| --- | --- | ---: | --- | ---: | ---: | ---: |
| LAPTOP | Cygwin | 32 | GCC 3.4.4 | 0.07 | 1.74 | 6.17 |
| LAPTOP | MinGW32 | 32 | GCC 3.4.2 | 0.07 | 1.74 | 3.67 |
| LAPTOP | Linux 2.4.20 | 32 | GCC 4.2.0 | 0.07 | 0.46 | 4.27 |
| ATLANTIS | Linux 2.6.18 | 32 | GCC 4.2.0 | 0.18 | 0.85 | 12.72 |
| IRO | FreeBSD 6.2 | 32 | GCC 3.4.6 | 0.15 | 1.65 | 23.03 |
| GRID | Linux 2.6.9 | 64 | GCC 3.4.5 | 0.04 | 0.27 | 4.63 |
| ARTHUR | Solaris 2.8 | 64 | GCC 3.0.2 | 0.78 | 17.51 | 26.09 |
| ZEUS | Solaris 2.9 | 64 | GCC 3.4.2 | 0.42 | 8.95 | 16.04 |
| ZEUS | Solaris 2.9 | 32 | GCC 3.4.2 | 0.44 | 9.23 | 14.83 |
| ZEUS | Solaris 2.9 | 32 | GCC 3.3 | 0.46 | 16.02 | 5.02 |
| ZEUS | Solaris 2.9 | 64 | GCC 3.3 | 0.43 | 21.03 | 5.38 |
| SOCRATES | IRIX 6.5 | 32 | CC 7.30 | 0.41 | 16.65 | 4.87 |
| SOCRATES | IRIX 6.5 | 64 | CC 7.30 | 0.42 | 16.35 | 5.43 |

*Table 2. Historical context-switch overhead (microseconds), transcribed from the 2007 report. The MinGW32 experiment used Pthreads-win32 and the MinGW32 MSys development kit; the report also records the build flag `CFLAGS=-D__SGI_LIBC_NAMESPACE_QUALIFIER=` for a legacy compiler configuration.*

In these experiments SJLJ consistently achieved lower context-switch overhead than MCSC. The original report attributes the difference to the smaller amount of state saved by the SJLJ implementation, while noting the portability advantages of the MCSC interface. POSIX-thread emulation generally incurred higher overhead than SJLJ. The comparison reflects the specific machines, system libraries and context implementations of the time; it does not predict current performance.

Current measurements should use the maintained benchmarks `uth_creation` and `uth_ctxsw`, with compiler, OS, CPU architecture, ABI, context method, stack size, recycling policy and build flags recorded alongside the results. No new timing results are reported in this edition.

### 3.6. Possible optimizations and continuing development

The original report proposed assembly-based context switching, native kernel-thread implementations, alternative synchronization primitives, non-blocking recycling queues, faster self-identification and avoidance of redundant driver-routine identification. Some of these options are now available in the source, including VP/TSD/stack-based self-identification and several recycling and synchronization policies.

Further development should distinguish correctness improvements from optional optimizations. In particular:

- Validate context switching and migration across native threads on modern Linux and macOS, especially ARM64.
- Introduce a native ARM64 context-switch implementation only after its ABI requirements and migration semantics have been established. It is a prospective performance optimization, not a feature of this revision.
- Review context-operation return values and runtime initialization failure handling.
- Consider a monotonic timer for benchmark measurements, with an explicit compatibility decision concerning the existing wall-clock API.
- Consider stack guard pages and improved stack-overflow diagnostics.
- Review the lifetime and memory-ordering requirements of lock-free queues before treating that optional backend as production ready.

## 4. Process Scope Threads (PSthreads) Library

### 4.1. Introduction

Kernel threads are execution entities known to the operating system. The operating system's scheduler maps them to physical or logical CPUs. A process supplies the shared address space and other process-wide resources. In a purely kernel-threaded application, the application relies on the OS for scheduling and incurs the associated thread management overheads.

User-level threads are instead managed by a runtime library within the address space of the application. Each thread has an execution context, a stack when needed, and management information. The runtime can create and schedule many lightweight threads over a fixed set of kernel threads, which act as virtual processors.

```mermaid
flowchart TD
    subgraph User[User level]
        ULT[User-level threads / tasks] --> S[PSthreads scheduler]
        S --> V0[VP 0]
        S --> V1[VP 1]
        S --> VN[VP N-1]
    end
    subgraph Kernel[Kernel level]
        K0[Kernel thread 0] --> OS[OS scheduler]
        K1[Kernel thread 1] --> OS
        KN[Kernel thread N-1] --> OS
        OS --> C0[CPU 0]
        OS --> C1[CPU 1]
        OS --> CM[CPU M-1]
    end
    V0 --> K0
    V1 --> K1
    VN --> KN
```

*Figure 3. Two-level threading model (redrawn from the original report).*

The hybrid model can exploit multiple processors while retaining low-overhead user-level context switching. The number of VPs determines the maximum runtime-level concurrency; the number of user-level threads reflects the available parallel work. The two numbers need not be equal.

### 4.2. Implementation issues

#### Ready queues and scheduling

Each VP runs a dispatch loop. The current runtime maintains a global ready queue, local ready queues and VP-specific private ready queues. Local queues support work stealing; private queues are used for work that should resume on a particular VP, including a parent awakened after `psthread_waitall()`.

The scheduler first performs pending cleanup and yield processing, then selects the next runnable thread. In the ordinary multi-queue configuration, selection considers a pending direct dispatch, the private queue, the local ready queue, the global ready queue and finally work stealing when enabled. The local, remote and global dequeue ends can be configured independently using runtime environment variables.

The stealing implementation searches remote VPs in progressively larger groups. This policy supports non-power-of-two VP counts and attempts nearby groups before expanding the search. Queue arrangement is a scheduling policy; physical CPU topology or affinity must be established separately.

PSthreads are non-preemptive with respect to the user-level scheduler. A running PSthread gives up its VP when it terminates or explicitly reaches a scheduling operation such as yield, wait, or a supported blocking synchronization call. The kernel can still preempt the VP itself. A blocking system call or native mutex acquisition may block the VP and consequently prevent other PSthreads on it from executing.

#### Lazy context allocation

`psthread_create()` allocates or reuses a PSthread descriptor, but does not normally allocate its underlying context. The caller explicitly enqueues the thread. When the scheduler selects that thread for its first execution, it obtains an underlying thread from UthLib. This lazy policy reduces memory use and delays stack allocation until work is actually dispatched. It also permits queued, not-yet-started tasks to be assigned to different VPs without moving an already initialized execution context.

A PSthread descriptor is distinct from an underlying thread descriptor. The former contains scheduler state, parent/child information, attributes, queue links and thread-local values; the latter owns the execution stack and saved machine context.

#### Automatic and application-controlled descriptor recycling

Ordinary descriptors created by `psthread_create()` are returned to a local or global recycling pool, or deallocated if recycling is disabled. A descriptor can be recycled only after execution has transferred to a safe context.

`psthread_create_ex()` supports application-controlled reuse. Descriptors marked with `_PS_DESC_PERSISTENT` (historically `0xFABE` in the `staticmem` field) remain allocated after thread completion. The next invocation can reuse the same descriptor without selecting it from the ordinary descriptor pool. Its underlying execution context is nevertheless released or recycled separately.

The caller must serialize reuse and deallocation of a given persistent descriptor. A descriptor must not be enqueued multiple times or reused while it remains part of a ready or waiting queue. The library provides `psthread_alloc_desc()`, `psthread_get_tsize()`, `psthread_free_desc()` and `psthread_set_fabe()` for this advanced mechanism.

#### Cached self-identification

The `parent` field in `psthread_attr_t` is an optional cached descriptor of the **calling PSthread**, not an arbitrary logical parent assignment. A caller that creates many children may obtain `psthread_self()` once and reuse the attributes in repeated creation calls. This eliminates repeated self-identification and retains direct access to per-VP recycling data.

A cached handle belongs to the calling PSthread, rather than to a fixed VP. If that PSthread migrates, the scheduler updates its VP identifier before it resumes. The cache remains valid for the lifetime of that PSthread.

Supplying another PSthread's descriptor is outside the API contract and may result in unsynchronized access to a remote VP's recycling queue and incorrect child accounting.

#### Explicit hierarchical synchronization

PSthreads differs fundamentally from the POSIX Threads join model. A joinable PSthread belongs to its creating PSthread's synchronization hierarchy; a POSIX joinable thread, by contrast, may normally be joined by another eligible thread in the process.

A PSthread maintains a counter of its outstanding joinable children. The counter is increased at creation and decreased when a joinable child terminates. All created joinable children must eventually be dispatched for execution. The parent calls `psthread_waitall()` to synchronize with them.

**A PSthread that creates joinable children must call `psthread_waitall()` before terminating. There is no implicit synchronization on return from its start routine or on a call to `psthread_exit()`.** The current runtime checks for outstanding children in `_psthread_exit()` while holding the descriptor lock and aborts if the counter is nonzero. The check detects a lifetime violation; it cannot detect omission of a redundant `waitall()` if every child has already completed. The caller is still required to follow the explicit synchronization contract.

The requirement also applies to the application's main PSthread. Returning from the C `main()` terminates the process and does not provide an implicit PSthreads join or runtime shutdown. Detached children are not counted and may outlive their parent, provided the process and any data they access remain alive.

The current implementation distinguishes a PSthread waiting for its children (`_PS_WAITING_ALL`) from one waiting on a condition variable or queue-based barrier (`_PS_WAITING`). This prevents the last child from incorrectly waking a parent that is blocked on an unrelated synchronization object.

#### Completion and recycling are distinct

The parent is notified before the terminating child's descriptor and underlying context are recycled. This minimizes parent-resumption latency and avoids making runtime cleanup part of the ordinary `waitall()` synchronization path.

In the normal scheduler path, if a parent resumes on the VP where its child has terminated, cleanup precedes the selection of the next runnable thread. If the parent resumes on another VP, it may proceed while the terminating child's VP is still completing cleanup. Consequently, `psthread_waitall()` guarantees completion of the children's application computation, but not necessarily completion of descriptor recycling.

For explicit reuse, `psthread_create_ex()` synchronizes with the child's descriptor lock and waits for `_PS_FREED` before reinitializing the descriptor. This synchronization is needed only for a descriptor that the application actually wants to reuse. `psthread_free_desc()` similarly checks availability and may return `EBUSY` if cleanup is incomplete.

```mermaid
sequenceDiagram
    participant P as Parent / VP A
    participant C as Child / VP B
    participant S as Scheduler / VP B
    P->>C: Create and enqueue child
    P->>P: psthread_waitall()
    C->>C: Finish application computation
    C-->>P: Decrement count and wake parent if last child
    C->>S: Transfer control for cleanup
    Note over P,S: Parent may resume before cleanup completes
    S->>S: Recycle context, mark descriptor _PS_FREED and unlock
    Note over P: Explicit descriptor reuse waits for _PS_FREED
```

The recommended programming sequence is create, enqueue, wait for the previous execution, and then reuse. Attempting to reuse an unfinished descriptor prematurely can prevent progress, especially on a single VP. The optional handoff mechanism has a distinct cleanup path and should be validated separately.

### 4.3. Application programming interface

The public interface is exported through `psthread.h`. Both C and C++ applications may include this header; C++ linkage guards are provided. `psthread_t` is an opaque PSthread handle.

#### 4.3.1. Initialization

```c
int psthread_init(int vps, unsigned long stacksize);
```

Initializes the runtime, including UthLib, per-VP queues, scheduler contexts and the requested number of virtual processors. Call it once before using other PSthreads routines. `vps` includes the initial VP of the application; `PSTHREADS_NVPS` can override it at startup. The requested count must be between 1 and the configured maximum. A stack size of zero selects the UthLib default. Returns zero on success or an error code; invalid counts and sizes are rejected with `EINVAL`, while some resource failures return `EAGAIN`.

The current public API does not provide a complete runtime finalization routine. Applications should explicitly synchronize with their joinable children before exiting and manage detached work as appropriate.

#### 4.3.2. Thread management

```c
typedef void *psthread_t;

typedef struct psthread_attr_tag {
    int detachstate;
    psthread_t parent;
} psthread_attr_t;

#define PSTHREAD_ATTR_INITIALIZER {PSTHREAD_JOINABLE, NULL}
```

`detachstate` selects joinable or detached behavior. A `NULL` attribute pointer uses the defaults. When not `NULL`, `parent` must be a cached reference to the calling PSthread, as described in Section 4.2.

| Routine | Description |
| --- | --- |
| `int psthread_create(psthread_t *t, psthread_attr_t *attr, void (*start)(void *), void *arg)` | Creates an unpublished, initially unscheduled PSthread. On success, returns zero and stores the handle in `*t`; an allocation failure can return `EAGAIN`. |
| `int psthread_create_ex(psthread_t *t, psthread_attr_t *attr, void (*start)(void *), void *arg)` | Creates or reuses an application-controlled descriptor. Initialize `*t` to `NULL` on first use, or supply an appropriately initialized persistent descriptor. |
| `int psthread_enqueue(psthread_t t, int queue)` | Inserts a thread in the specified ready queue. `-1` denotes the global ready queue; a valid VP index denotes a local queue (subject to build configuration). |
| `int psthread_enqueue_head(psthread_t t, int queue)` | Inserts a thread at the head of the selected ready queue. |
| `int psthread_enqueue_tail(psthread_t t, int queue)` | Inserts a thread at the tail of the selected ready queue; `psthread_enqueue()` uses this path. |
| `int psthread_enqueue_tail_prv(psthread_t t, int queue)` | Inserts a thread at the tail of a specified VP's private ready queue. |
| `int psthread_enqueue_bunch_tail(psthread_t *threads, int nthreads, int queue)` | Submits an array of distinct, unpublished thread descriptors to a ready queue. Useful for amortizing queue-lock overhead in bulk submission. |
| `int psthread_waitall(void)` | Synchronizes with the calling thread's outstanding joinable children. Returns **1** if there are no outstanding children at entry, or **0** if it suspends to wait for them. Does not necessarily wait for descriptor recycling. |
| `void psthread_exit(void)` | Terminates the current PSthread, subject to the explicit child-synchronization contract. Returning from the start routine has the same normal termination behavior. |
| `void psthread_yield(void)` | Voluntarily releases the current VP to allow the scheduler to execute other work. |
| `psthread_t psthread_self(void)` | Returns the current PSthread handle. |
| `psthread_t psthread_self_ex(int vp)` | Obtains the current PSthread handle using a known VP. |
| `void psthread_switch_and_yield(psthread_t from, psthread_t to)` | Advanced work-first direct-switch operation. Intended for switching from the current thread to a newly created, unpublished destination thread. General resumption of existing contexts through this interface needs further review. |

The enqueue routines return zero on success and may return `EINVAL` for invalid queue indices or other invalid parameters. Handles must refer to valid descriptors in the appropriate state; submission and reuse are not safe for arbitrary or concurrently recycled handles.

**Example: explicit hierarchical synchronization and cached attributes**

```c
#include <psthread.h>
#include <stdio.h>
#include <stdlib.h>

#define NTASKS 16

static void work(void *arg)
{
    int *value = arg;
    *value *= *value;
}

static void parallel_work(void *arg)
{
    (void)arg;
    int values[NTASKS];
    psthread_t threads[NTASKS];
    psthread_attr_t attr = PSTHREAD_ATTR_INITIALIZER;

    attr.parent = psthread_self();

    for (int i = 0; i < NTASKS; ++i) {
        values[i] = i;
        if (psthread_create(&threads[i], &attr, work, &values[i]) != 0)
            abort();
    }

    if (psthread_enqueue_bunch_tail(threads, NTASKS, -1) != 0)
        abort();

    psthread_waitall();

    for (int i = 0; i < NTASKS; ++i)
        printf("%d -> %d\n", i, values[i]);
}

int main(void)
{
    psthread_t root;

    if (psthread_init(4, 0) != 0)
        return EXIT_FAILURE;
    if (psthread_create(&root, NULL, parallel_work, NULL) != 0)
        abort();
    if (psthread_enqueue(root, -1) != 0)
        abort();

    psthread_waitall();
    return EXIT_SUCCESS;
}
```

The nested `parallel_work` thread explicitly waits for its own children before its local data goes out of scope and before its descriptor may be recycled. The initial PSthread similarly waits for `root`.

**Application-controlled descriptor allocation**

| Routine | Description |
| --- | --- |
| `int psthread_get_tsize(void)` | Returns the private descriptor size, for advanced allocation or indexing. |
| `char *psthread_alloc_desc(int n)` | Allocates and initializes an array of `n` persistent descriptors; returns `NULL` on failure. |
| `void psthread_set_fabe(psthread_t t)` | Initializes an externally prepared descriptor as persistent and available; use only with suitably allocated, not-yet-initialized storage. |
| `int psthread_free_desc(char *base, int n)` | Releases an application-owned, free-compatible descriptor allocation, after verifying that all `n` descriptors are persistent and `_PS_FREED`. Returns `EBUSY` if not available or `EINVAL` for invalid basic parameters. The caller must ensure exclusive ownership and pass the correct base and count. |

When reusing descriptors returned from `psthread_create_ex()`, the normal pattern is to enqueue and wait for each execution before creating the next one with that same handle. When freeing immediately after `waitall()`, allow for an `EBUSY` result if cleanup is still in progress; do not directly free the descriptor or destroy a mutex that another VP may be using.

#### 4.3.3. Execution environment

| Routine | Description |
| --- | --- |
| `int psthread_nvps(void)` | Returns the number of VPs. |
| `int psthread_current_vp(void)` | Returns the VP on which the current PSthread is executing. |
| `pthread_t psthread_vpid(int vp)` | Returns the POSIX thread identifier associated with a valid VP index. |
| `unsigned long psthread_vp_self(void)` | Returns a legacy numeric representation of the current native thread identifier. |
| `int psthread_stealing(int status)` | Changes the work-stealing flag and returns its previous value. The shared policy flag still needs a memory-consistency review for concurrent updates. |

VP IDs must be valid in the current runtime configuration. Native `pthread_t` values should be treated as opaque; portable identity comparisons use the POSIX interface.

#### 4.3.4. Synchronization

PSthreads lock primitives wrap POSIX mutexes or spinlocks, depending on the configuration. They are **not user-level-thread-aware**: contending for a native lock may block or spin/yield a whole VP. A PSthread should not hold a native mutex across a scheduling operation that can cause migration or allow another PSthread on the same VP to wait for that lock. The runtime's internal lock-transfer paths are separate and have specific same-kernel-thread ownership requirements.

```c
void psthread_lock_init(psthread_lock_t *lock);
int  psthread_lock_acquire(psthread_lock_t *lock);
int  psthread_lock_try_acquire(psthread_lock_t *lock);
int  psthread_lock_release(psthread_lock_t *lock);
void psthread_lock_destroy(psthread_lock_t *lock);
```

The lock-acquisition, try-acquisition and release wrappers have integer return types. Successful native mutex operations return zero; failures are represented by native error codes where propagated by the configured backend. Try-acquisition can return `EBUSY`.

#### 4.3.5. Condition variables

PSthreads condition variables use queues of suspended user-level threads. Waiting on a condition variable suspends a PSthread rather than inherently suspending its VP. The caller holds the associated application lock before invoking the wait operation. The wait routine releases that lock before suspension and reacquires it before returning. As with POSIX condition variables, application predicates should be tested in a loop.

```c
void psthread_cond_init(psthread_cond_t *cond);
void psthread_cond_wait(psthread_cond_t *cond, psthread_lock_t *lock);
void psthread_cond_signal(psthread_cond_t *cond);
void psthread_cond_broadcast(psthread_cond_t *cond);
void psthread_cond_destroy(psthread_cond_t *cond);
```

`psthread_cond_signal()` makes one waiting PSthread runnable; `psthread_cond_broadcast()` makes all current waiters runnable. Destruction requires that no threads are waiting and no operations are in progress. The extended routines `psthread_cond_wait_ex()` and `psthread_cond_signal_ex()` provide optimized/internal-style variants with additional caller responsibilities; in particular, the latter uses a bare dequeue and requires appropriate queue ownership or external synchronization.

The queue-based condition-variable implementation assumes the ordinary locked queue backend. The optional lock-free queue configuration should not be assumed compatible with all condition-variable operations.

#### 4.3.6. Barriers

The original PSthreads barrier follows the condition-variable-based approach presented by Butenhof [1]. A fixed number of participants synchronize at a barrier generation before any may proceed.

```c
int psthread_barrier_init(psthread_barrier_t *barrier, int count);
int psthread_barrier_wait(psthread_barrier_t *barrier);
int psthread_barrier_destroy(psthread_barrier_t *barrier);
```

The regular barrier returns a distinct serial-participant result (`-1`) for the last arriving thread and zero for other successful participants.

The extended fast barrier has two possible implementations, selected at configuration time: a yield-based scheme using cache-line-padded arrival indicators and a queue-based scheme using suspended thread descriptors.

```c
int psthread_barrier_init_ex(psthread_barrier_ex_t *barrier, int count);
int psthread_barrier_wait_ex(psthread_barrier_ex_t *barrier, int id);
int psthread_barrier_destroy_ex(psthread_barrier_ex_t *barrier);
```

The fast barrier uses participant IDs, which must be unique and valid for the barrier's configured count. The yield-based variant has designated participant behavior. Initialize barrier storage to zero before first initialization, and destroy a barrier before changing its participant count or discarding it. Do not destroy a barrier while threads are using it. Memory ordering in the fast barrier requires further verification on modern multicore architectures.

#### 4.3.7. Thread-local storage (TLS)

PSthreads provides a limited form of user-level thread-local storage, independent of the POSIX TSD used to identify VPs. The current `MAX_TLS_KEYS` is **16**. TLS entries are reset when a PSthread descriptor is created or reinitialized.

```c
int   psthread_key_create(psthread_key_t *key, void *destructor);
int   psthread_key_delete(psthread_key_t key);
int   psthread_setspecific(psthread_key_t key, const void *value);
void *psthread_getspecific(psthread_key_t key);
int   psthread_setspecific_ex(psthread_t thread, psthread_key_t key,
                             const void *value);
void *psthread_getspecific_ex(psthread_t thread, psthread_key_t key);
int   psthread_key_clone(psthread_t source, psthread_t destination);
```

The ordinary setter/getter use the calling PSthread. The `_ex` variants access the supplied descriptor, while `psthread_key_clone()` copies its TLS values to another descriptor. Applications must synchronize such explicit access appropriately and supply valid keys and live descriptors.

Unlike complete POSIX TSD semantics, the current key creation routine does not use the destructor argument. Key deletion releases a slot but does not clear existing values in all descriptors. Therefore the application must coordinate key deletion/reuse and value ownership. Full TLS destructor semantics and additional bounds and concurrency checks remain future work.

#### 4.3.8. Auxiliary routines

- `double psthread_gettime(void)`: returns time in seconds via UthLib.
- `void psthread_vp_sleep(int ms)`: suspends the current kernel thread, including the user-level thread currently running on it. It is not an asynchronous user-level sleep.
- `void psthread_version(void)` and `void psthread_stats(void)`: report version and runtime statistics.

#### 4.3.9. Important programming rules

1. Initialize the runtime before any thread operation.
2. Separate creation from scheduling: every joinable thread created must eventually be scheduled.
3. Cache only the calling PSthread in `attr.parent`.
4. Call `psthread_waitall()` before terminating a PSthread that has created joinable children. A child's argument and any shared data it uses must remain valid until completion.
5. Do not assume that `psthread_waitall()` implies that all runtime recycling has completed. Use the persistent-descriptor interfaces when explicit descriptor reuse or deallocation is required.
6. Use native locks only with due regard for VP blocking and native-thread ownership. Do not hold a native lock across a potentially migrating scheduling point.
7. Do not assume that a normal POSIX blocking call, including `psthread_vp_sleep()`, yields only the calling user-level thread.

### 4.4. PSthreads-specific configuration options

The original runtime allowed either a single global ready queue or local ready queues, optional work stealing, and selectable idle-VP behavior. The current implementation also exposes a separate fast barrier policy and an optional direct handoff path.

| Option | Purpose |
| --- | --- |
| `--enable-singlequeue` | Uses the global queue for ordinary ready work instead of the local/global policy. VP-private scheduling queues still exist. Disabled by default. |
| `--enable-stealing` | Defines the work-stealing configuration macro. In the reviewed implementation the actual initial stealing flag is also controlled by `PSTHREADS_STEALING`; set that variable explicitly when testing stealing. |
| `--disable-yieldvp` | Disables the idle-VP `sched_yield()` policy (enabled by default). The alternative idle path uses a short `nanosleep()`. |
| `--with-barrier=yield` or `queue` | Chooses the fast barrier implementation; default `yield`. |
| `--enable-handoff` | Enables the optional direct termination-to-successor handoff path. Disabled by default; validate separately. |
| `--enable-psstats` | Enables PSthreads runtime statistics. |

#### Runtime environment variables

These environment variables are interpreted during `psthread_init()` in the current source.

| Variable | Meaning |
| --- | --- |
| `PSTHREADS_NVPS` | Overrides the requested VP count with a valid integer in `1..MAX_VPS`. |
| `PSTHREADS_STEALING` | Initial work-stealing policy: `0` disabled, `1` enabled, `2` dynamic (the fast queue-based barrier can change the global flag). The flag starts disabled unless activated. |
| `PSTHREADS_BINDCPU` | Presence requests VP/CPU binding on platforms with supported affinity functionality. On the reviewed implementation, Linux affinity is handled explicitly. |
| `PSTHREADS_LDQ` | Local dequeue end: `H`/`h` head, `E`/`e` end. |
| `PSTHREADS_RDQ` | Remote dequeue end: `H`/`h` head, `E`/`e` end. |
| `PSTHREADS_GDQ` | Global dequeue end: `H`/`h` head, `E`/`e` end. |

## 5. Configure, build and test

### 5.1. Configuration reference

The current Autotools configuration is defined in `configure.ac`. It supersedes the older configuration descriptions in the original report. To see the precise options for a particular checkout, run `./configure --help`.

| Common option | Description / default |
| --- | --- |
| `--with-maxvps=N` | Maximum supported virtual processors; configure default 16. |
| `--with-sync=METHOD` | `mutex`, `mutex_try` (default), `spin`, `spin_try`. |
| `--with-recycling=METHOD` | `local` (default), `global`, `none`. |
| `--with-cachelinesize=N` | Overrides detected/default cache-line size. |
| `--enable-debug` | Adds `-g -DDEBUG` through `DEBUG_FLAG`; enables debug-only validation. It does not itself disable compiler optimization. |
| `--enable-lockfree` | Enables optional lock-free LIFO queues; disabled by default. Experimental pending correctness review. |

| UthLib option | Description / default |
| --- | --- |
| `--with-csm=METHOD` | `sjlj` or `mcsc`; defaults to MCSC on Apple Silicon Darwin and SJLJ otherwise. |
| `--enable-asmsjlj` | Enables built-in assembly SJLJ where available; disabled by default. |
| `--enable-uth2pth` | Selects legacy POSIX-thread emulation; disabled by default. |
| `--enable-stackalign64` | Selects 64-byte instead of page-aligned execution stacks. |
| `--enable-mmap` | Selects mapped stack allocation instead of the default heap allocation. |
| `--with-si=METHOD` | `vpid` (default), `tsd`, `stack`. |
| `--enable-keepcurrent` | Enables tracking of the current underlying thread (automatically enabled by VP-based identification). |
| `--enable-uthstats` | Enables UthLib statistics. |

PSthreads options and environment variables are described in Section 4.4. `--enable-handoff` and `--enable-lockfree` are optional paths; the ordinary locked queue, non-handoff configuration is the recommended initial validation configuration.

### 5.2. Building on Linux or macOS

Use a C compiler, POSIX Threads, GNU Make, and Autotools if the build system needs regeneration. The repository includes generated configuration and Makefiles. After modifying `configure.ac` or `Makefile.am`, regenerate them with:

```sh
autoreconf -fiv
```

An explicit MCSC configuration for a Linux system with a usable `ucontext` implementation is:

```sh
./configure CC=gcc \
    --with-csm=mcsc \
    --with-sync=mutex \
    --with-si=vpid \
    --with-maxvps=64 \
    --with-recycling=local \
    --enable-stealing \
    --disable-handoff --disable-lockfree
make -j8
make check
```

For native Apple Silicon macOS, the repository README records a Clang/MCSC build. A corresponding command, with the current configuration automatically supplying Darwin feature-test macros, is:

```sh
./configure CC='clang -std=gnu17' \
    CFLAGS='-O2 -Wno-deprecated-declarations' \
    --with-csm=mcsc \
    --with-sync=mutex \
    --with-si=vpid \
    --with-maxvps=64 \
    --with-recycling=local \
    --enable-stealing \
    --disable-handoff --disable-lockfree
make -j8
make check
```

The `ucontext` interfaces are legacy interfaces and can trigger deprecation diagnostics on macOS; suppressing a diagnostic does not establish backend correctness. The `configure` probes and the migration test should be used to verify the particular compiler and operating system. These commands illustrate the reviewed configuration rather than a newly executed build report.

To enable debug checks, append `--enable-debug` when configuring. For a debug-friendly, unoptimized build, also choose suitable compiler flags (e.g. `CFLAGS='-O0 -g'`).

Applications can link against the built static libraries. For example, from the repository root, an application saved as `example.c` can be built with:

```sh
cc -Iinclude -Iuth -Ipsthread example.c \
    -Lpsthread -lpsthread -Luth -luth -pthread -o example
```

Use compatible compiler/ABI settings and any platform-specific flags required by the configured library. C++ examples are available in `cpp_tests/`; link the C libraries with the C++ driver when building a C++ application.

### 5.3. Tests and benchmarks

Functional tests and benchmarks are now separated. The current Automake `TESTS` lists contain:

| Directory | Functional tests run by `make check` |
| --- | --- |
| `uth_tests/` | `uth_test`, `uth_create_sp` |
| `psthread_tests/` | `ps_test` |

The separate `bench` targets run the following programs:

| Directory | Benchmarks |
| --- | --- |
| `uth_tests/` | `uth_creation`, `uth_ctxsw` |
| `psthread_tests/` | `ps_self`, `ps_bench`, `ps_bunch` |

```sh
make check
make -C uth_tests bench
make -C psthread_tests bench
```

Further test programs exercise yielding/blocking, condition variables, barriers and direct work-first switching. These are not all part of the current automated test list. A useful extension of the test suite is to verify nested joinable tasks, incorrect termination with outstanding children (expected failure), detached children, persistent descriptor reuse after remote completion, condition-variable waiting with outstanding children, and the supported C++ interfaces.

For scheduling tests, vary VP count and enable stealing explicitly. For example, after building the tests:

```sh
for n in 1 2 3 4 5 6 7 8 16 17; do
    PSTHREADS_NVPS="$n" PSTHREADS_STEALING=1 \
        ./psthread_tests/ps_test || exit 1
done
```

Choose counts within the configured maximum. For comprehensive validation, also test local/global/no recycling, mutex and mutex-try synchronization, heap/mapped stacks, and the selected self-identification and barrier implementations independently.

## 6. Current implementation status and future work

The current revision preserves the original two-level design and explicitly hierarchical programming model. Recent changes include modernized Autotools configuration; native Darwin/ARM64 MCSC configuration; 128 KiB default and minimum stack allocation; explicit stack allocation ownership; aligned allocation and matching deallocation; persistent descriptor handling; cached parent identity; separated child-waiting and condition-waiting states; explicit termination checks; documented completion/recycling semantics; C++ linkage guards; and separated functional tests and benchmarks.

Several areas remain candidates for further review, rather than established features:

| Area | Remaining work |
| --- | --- |
| Memory consistency | Audit shared scheduling state, lockless queue observations, shared stealing flags and fast-barrier arrival/sense variables; establish appropriate C memory-ordering rules, particularly for ARM64. |
| Context management | Check MCSC errors and validate migration, self-identification and context-reinitialization behavior across supported platforms. |
| Optional scheduling paths | Review direct handoff, general direct switching, and lock-free queue compatibility and reclamation independently. |
| Initialization and finalization | Complete initialization failure handling; design explicit runtime shutdown and cleanup of worker kernel threads, scheduler contexts and remaining resources. |
| TLS | Complete destructor semantics, safe key reuse and explicit-descriptor access rules if full TLS support is required. |
| Sleep and I/O | Consider user-level-aware suspension rather than blocking an entire VP. |
| Performance | Measure current context-switch, creation, reuse and scheduling overhead on x86-64 and ARM64; compare MCSC with a future native context backend. |
| Regression testing | Expand functional tests and configuration coverage, and verify behavior under both ordinary and exceptional execution paths. |

These open items do not change the intended programming contract: PSthreads is a non-preemptive, two-level runtime with explicit scheduling and explicit synchronization of joinable children, not a drop-in implementation of all POSIX Threads semantics.

## References

References from the original technical report are retained for historical context. Some original project URLs may no longer be active.

1. Butenhof, D. R. Programming with POSIX Threads. Addison-Wesley Professional Computing Series, Addison-Wesley, May 1997. ISBN: 978-0-201-63392-4. Publisher's website.
2. Engelschall, R. S. Portable Multithreading: The Signal Stack Trick for User-Space Thread Creation. Proceedings of the USENIX Annual Technical Conference (USENIX ATC 2000), San Diego, California, USA, pp. 239–250, June 2000. Publication | Full text.
3. Hadjidoukas, P. E. Unix ucontext_t Operations on Windows Platforms. The Code Project, Threads, Processes and IPC, May 2003. Internet Archive | Author's publication list.
4. Keppel, D. Tools and Techniques for Building Fast Portable Threads Packages. Department of Computer Science and Engineering, University of Washington, Seattle, Technical Report UW-CSE-93-05-06, 1993. Full text (PDF).
5. Mozilla. Netscape Portable Runtime (NSPR). Documentation | API reference.
6. The Open Group and IEEE. The Open Group Base Specifications, Issue 6, IEEE Std 1003.1, 2004 Edition. POSIX.1-2004 | User context management: makecontext and swapcontext.
7. Shekhtman, G., and Abbott, M. State Threads Library for Internet Applications. Original project archive | Source code and subsequent development.
8. The Open Group and IEEE. The Open Group Base Specifications, Issue 8, IEEE Std 1003.1-2024. Portable Operating System Interface (POSIX), June 2024. POSIX.1-2024 | Single UNIX Specification, Version 5.


### Source files for the updated edition

The following paths refer to the PSthreads repository. The revision cited at the beginning of this report fixes the source snapshot used for the updates.

- [Original report (PDF)](psthreads_report.pdf)
- [UthLib public API](../uth/uth.h), [configuration constants](../uth/uth_opt.h), [context and scheduling implementation](../uth/sched.c), [stack allocation](../uth/stk.c), [internal definitions](../uth/uth_common.h)
- [PSthreads public API](../psthread/psthread.h), [runtime implementation](../psthread/psthread.c), [internal definitions](../psthread/common.h)
- [Synchronization and queue headers](../include/locks.h), [queue selection](../include/queues.h)
- [Autotools configuration](../configure.ac), [README](../README)
- [UthLib test definitions](../uth_tests/Makefile.am), [PSthreads test definitions](../psthread_tests/Makefile.am), [C++ examples](../cpp_tests)
