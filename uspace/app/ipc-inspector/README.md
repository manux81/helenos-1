# IPC Inspector

Native graphical inspector for HelenOS. It uses libui and libgfx, without
external libraries or a tracing daemon.

Start from the desktop's Applications menu (IPC Inspector), or run:

    /app/ipc-inspector
    /app/ipc-inspector -o /tmp/diagnostics.json

The Tasks and Services tabs list live objects. Filter by name, ID, or
(in Services) registered supplier. Page through the catalog and click a row
to focus the graph. The graph shows the selected node and its direct
neighbors; use Prev/Next to browse and click a neighbor to change focus.
IN/OUT indicates connected phones from/to the selected task (parallel
phones are aggregated by peer and direction). REG/OWNER is the location
service's registration relationship, *not an observed IPC call*.

The diagnostic panel shows cumulative task IPC counters, thread count,
resident and virtual memory, and user/kernel CPU cycles. Selecting a
service exposes its supplier; select that task to see its task-wide
counters. The graph displays average completed round-trip latency for
each task-to-task relation, weighted by the number of measured calls
on its connected phones. The detail panel shows separate task-wide
sample counts, minimum, average and maximum. Counters are cumulative.
Message counters per phone/service and service-specific latency are
still unavailable.

Export JSON saves the entire snapshot, including individual thread
records, not only the filtered page. By default the path is
`/tmp/ipc-inspector.json`; use `-o` for another destination. Existing
files at that path are overwritten. Export is queued on the sampling
fibril, so it may take a few seconds. Errors appear in the status bar.
The export records IDs as strings for lossless 64-bit handling and
unavailable collections/statistics as JSON null (service discovery
is best-effort, with an explicit completeness indicator). Schema version 2
adds per-task and per-phone `round_trip_latency`, including sample count,
sum, min, mean_floor, max and last in separate clock units.

## Data collection

- `stats_get_tasks()`, `stats_get_threads()`, `stats_get_ipccs()` read
  the kernel sysinfo ABI. Connected phones provide task-to-task edges,
  not method IDs or service-level routing. No IPC traffic is intercepted.
- `loc_get_namespaces()` / `loc_get_services()` enumerate all registered
  services, including those outside categories. `loc_service_get_name()`
  and `loc_service_get_server_name()` provide names.
- A small extension to locsrv/libc records the registering IPC sender's
  task ID and returns it via `loc_service_get_server_task()`.
  The method is appended to the existing protocol; the task ID is returned
  in two 32-bit words for 32-bit compatibility. It does not guess ownership
  from names. Null services and old locsrv implementations have no owner
  information.
- A small correctness fix in kernel sysinfo returns only the initialized
  entries of the connected-phone snapshot. The counting pass reserves
  space for all phone capabilities whereas the gathering pass includes
  only connected phones; without the fix unused tail entries could appear
  as spurious connections.
- The collection/export fibril does all slow queries outside the UI lock;
  it swaps a complete snapshot while holding the lock, then releases the
  previous snapshot. Sampling happens every two seconds after collection.
  A hung location service can stall sampling, but does not make the UI
  wait on a collection query.
- Separate queries are not an atomic system-wide snapshot. Tasks and
  services can change between queries; unknown endpoints are explicitly
  labeled and no service connection is inferred. Namespace enumeration
  returns zero for some errors, so completeness is necessarily best-effort.
  The inspector itself creates normal IPC connections while it observes.

## IPC round-trip latency

Enable or disable `CONFIG_IPC_LATENCY` in the kernel configuration.
The amd64 profile enables it by default; other profiles opt in.
It adds no tracing daemon or message-content capture. Rebuild the kernel
and all userspace together: `stats_task_t` and `stats_ipcc_t` have changed
size, so old binaries using the previous sysinfo stats ABI are not compatible.

- Start: initial enqueue of a non-discarded request on a connected phone.
- Finish: removal of its answer from the original caller's answerbox.
  Includes time queued at the receiver, server processing, forwarding,
  scheduling and waiting for the caller to dequeue the answer. This is
  round-trip time, **not** one-way kernel IPC overhead.
- Forwarding preserves the initial timestamp and attribution to the
  original phone. Forgotten calls, notifications, pre-forgotten calls,
  synthetic send failures before enqueue and discarded hangup answers
  are excluded. Replies returning an application/kernel error after a
  real enqueue are still completed requests, not necessarily successes.
- On amd64, same-CPU samples use serialized TSC reads and the existing
  boot-calibrated CPU frequency. The conversion to ns is an **estimate**,
  not calibrated nanosecond accuracy; TSC frequency can differ from boot
  calibration. Samples with mismatched CPU, unavailable frequency,
  backwards TSC or disagreement with the coarse clock (over two ticks)
  fall back to the portable clock. Cross-CPU TSCs are never subtracted.
- The portable bucket records actual differences in the system's
  CPU0-updated uptime clock ticks: 10 ms/tick at HZ=100. Zero ticks
  means the timestamps fell in the same tick, not zero elapsed time.
  The two buckets are kept separate; integer means are rounded down.
- Task aggregates cover all measured outgoing calls over its lifetime.
  Phone aggregates cover each phone's lifetime and disappear from the
  topology when the phone disconnects. The graph aggregates only
  currently connected phones. It preferentially displays the TSC
  bucket's mean if present, otherwise the coarse bucket's mean; the
  export preserves both. A bucket with no samples is null, never a fake
  zero measurement. The registration edges do not receive latency values.
- Counters are updated under the existing caller-task lock and no
  allocation occurs on the instrumentation hot path.

For the same connection-level measurements from a shell:

    stats --ipc-latency

Existing `stats -ai` output remains unchanged.

## Essential validation

From a HelenOS-supported build host with the project's usual toolchain:

    mkdir -p build-ipc
    cd build-ipc
    /path/to/helenos-new-gui/configure.sh amd64
    ninja
    ninja image_path

Boot the new image using the project's usual QEMU command (replace the
ISO path, do not use a previous image).

1. Open IPC Inspector. Compare its Tasks tab with `stats` and Services
   tab with `loc` (which only shows categorized services). Compare
   connected phones with `stats -ai`.
2. Open and close a Terminal. After refresh check that the task appears
   and disappears. Select a task and click an IN/OUT peer, then select a
   service and click OWNER. Verify filtering and both page controls.
3. Export JSON and inspect `/tmp/ipc-inspector.json` with `cat`. Verify
   IDs, names, thread records, and counters match actual snapshots.
   Verify sampled RTT buckets contain measured values and the empty
   buckets are null. Per-connection message counters remain null.
   Run `stats --ipc-latency` and compare the connected phones with the
   graph; exercise a Terminal to generate more outgoing IPC.
4. Run the existing libc PCUT loc suite. Its server_register test now
   also checks both supplier-task IDs, checks connected-phone endpoints
   are nonzero and include the testing task, and checks querying a
   removed service returns ENOENT. It also checks that real locsrv
   requests increase the task's completed-RTT sample count, that
   observed min/mean/max/last are consistent, that the phone has measured
   samples, and that disabled instrumentation keeps the sample counts zero.

## Scope of first version

The graph is a navigable one-hop view rather than a full-system force
layout. Individual thread records are in JSON; the task detail panel
shows thread count. Per-service routing, method-level traces, latency
histograms and per-connection message counters are future instrumentation work.
The fixed window is sized for the branch's default 1024x768 display.
