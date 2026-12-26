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
counters. The kernel exposes neither message counts per phone/service
nor per-call or per-connection latency; these remain unavailable, not zero
or inferred measurements.

Export JSON saves the entire snapshot, including individual thread
records, not only the filtered page. By default the path is
`/tmp/ipc-inspector.json`; use `-o` for another destination. Existing
files at that path are overwritten. Export is queued on the sampling
fibril, so it may take a few seconds. Errors appear in the status bar.
The export records IDs as strings for lossless 64-bit handling and
unavailable collections/statistics as JSON null (service discovery
is best-effort, with an explicit completeness indicator).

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
  as spurious connections. The ABI is unchanged; no tracing added.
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
   Latency and per-connection counters must be null.
4. Run the existing libc PCUT loc suite. Its server_register test now
   also checks both supplier-task IDs, checks connected-phone endpoints
   are nonzero and include the testing task, and checks querying a
   removed service returns ENOENT.

## Scope of first version

The graph is a navigable one-hop view rather than a full-system force
layout. Individual thread records are in JSON; the task detail panel
shows thread count. Per-service routing, method-level traces, latency
histograms and per-connection counters are future instrumentation work.
The fixed window is sized for the branch's default 1024x768 display.
