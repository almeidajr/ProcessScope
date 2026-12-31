# Keep the monitoring view one module that returns UTF-8

`monitoring_view` turns each **Monitoring Observation** and each user action into everything the window shows. It has no Win32 types, so tests can check it with fixed inputs and times. We decided three things about it in [#102](https://github.com/almeidajr/ProcessScope/issues/102):

- **It stays one module.** The status line needs facts from the table, such as the number of **Waiting Processes**. If they were split, the window would have to coordinate them. The view may have private modules inside it, as long as the window sees only the view.
- **It shares no Process Continuity rules with the engine.** The rules differ when a process has no creation time. The engine then treats the continuity as unknown and gives no **CPU Usage**, while the table falls back to PID and name. The view also compares each **Process Snapshot** with what the table last showed, and the engine compares it with the preceding capture.
- **It returns UTF-8, and the window converts it.** The [C++ guidelines](../cpp-guidelines.md) keep UTF-16 at the Windows API boundary, and the view is not part of it. For the same reason it does not sort names with `CompareStringOrdinal`, which would bring Windows calls and UTF-16 into the view for a rare case.

**Consequences:** the view and the engine each have their own code to match processes, and a change to one does not have to fit the other. Names sort without regard to case for A to Z only, so names that differ only in the case of an accented letter sort apart. The window converts every text it shows.
