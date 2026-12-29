# ProcessScope

ProcessScope describes Windows processes and their resource use in a single
capture or over time.

## Language

**Monitoring Session**

A continuous run of monitoring at one interval, from its start until it is
paused, stopped or given a new interval. Comparisons and observation numbers
start again with each session.

**Monitoring Observation**

The outcome of one completed sampling attempt, including its timing and any
diagnostics. A successful or degraded attempt includes a **Process Snapshot**
and any measured changes. A failed attempt has no snapshot.

**Monitoring Problem**

The reason a **Monitoring Observation** is degraded or failed. A degraded
observation lists processes without **CPU Usage** or memory. A failed one has
no **Process Snapshot**.

**Process Snapshot**

The set of process entries returned by one Windows capture, including entries
for processes that exit before the snapshot is displayed.

**Process Instance**

One execution of a process from creation to exit.

**Process Identity**

The combination of process identifier (PID) and creation time used to
distinguish one **Process Instance** from another.

**Process Continuity**

Whether two observations of the same PID in consecutive **Process Snapshots**
represent the same **Process Instance**.

**Process Arrival**

A **Process Instance** appears in the current **Process Snapshot** after
being absent from the preceding one.

**Process Departure**

A **Process Instance** observed in the preceding **Process Snapshot** is
absent from the current one.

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
