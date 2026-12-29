# ProcessScope

ProcessScope describes Windows processes and their resource use in a single
capture or over time.

## Language

**Monitoring Observation**

The outcome of one completed sampling attempt, including its timing and any
diagnostics. A successful or degraded attempt includes a **Process Snapshot**
and any measured changes. A failed attempt has no snapshot.

**Process Snapshot**

The set of process entries returned by one Windows capture, including entries
for processes that exit before the snapshot is displayed.

**Working Set**

The number of bytes of pageable memory currently resident in RAM for a process.
Shared pages can count toward several processes' working sets.
_Avoid_ Total RAM usage, private working set

**Private Bytes**

The number of bytes of private memory currently committed to a process,
including memory outside its **Working Set**.
_Avoid_ Pagefile usage, private RAM

**CPU Usage**

The percentage of time across all active logical processors that a process
spent executing in user or kernel mode during the measured interval between
two consecutive **Process Snapshots**. Each logical processor contributes
equally regardless of clock frequency.
