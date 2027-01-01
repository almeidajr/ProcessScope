# ProcessScope

ProcessScope describes Windows processes and their resource use over time.

## Language

**Monitoring Session**

A continuous run of monitoring at one interval, from its start until it is
paused, stopped or given a new interval. **CPU Usage** and observation numbers
start again with each session.

**Monitoring Observation**

The outcome of one completed sampling attempt, including its timing and any
diagnostics. A successful or degraded attempt includes a **Process Snapshot**
and any measured **CPU Usage**. A failed attempt has no snapshot.

**Monitoring Problem**

The reason a **Monitoring Observation** is degraded or failed. A degraded
observation lists processes without **CPU Usage** or memory. A failed one has
no **Process Snapshot**.

**Process Snapshot**

The set of process entries returned by one Windows capture, including entries
for processes that exit before the snapshot is displayed.

**Process Filter**

The text that limits which processes the table shows. A process matches if its
name contains the text or its PID starts with it. It does not change what is
captured.
_Avoid_ Search, query

**Process Instance**

One execution of a process from creation to exit.

**Process Identity**

The combination of process identifier (PID) and creation time used to
distinguish one **Process Instance** from another.

**Parent PID**

The PID Windows recorded for the parent when a **Process Instance** began.
The PID may since have been reused by another **Process Instance**.

**Process Account**

The user account associated with the primary access token of a
**Process Instance**.

**Process Uptime**

The elapsed time since a **Process Instance** began, including time spent idle.

**Process Continuity**

Whether the same PID in two compared **Process Snapshots** represents the same
**Process Instance**.

**Process Arrival**

A **Process Instance** appears in a **Process Snapshot** after being absent
from the earlier one it is compared with.

**Process Departure**

A **Process Instance** in the earlier of two compared **Process Snapshots** is
absent from the later one.

**Waiting Process**

A **Process Instance** in the latest **Process Snapshot** that the table does
not show yet, because rows have not moved since it appeared.

**Held Order**

The state in which rows keep their places because the user is working in the
table.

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

**Cumulative CPU Time**

The total time all threads of a **Process Instance** have spent executing in
user or kernel mode since creation. Threads running in parallel can bring
this total above **Process Uptime**.
