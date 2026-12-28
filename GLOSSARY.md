# ProcessScope

ProcessScope describes Windows processes and their memory use in a single capture.

## Language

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
