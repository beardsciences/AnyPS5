# libSceNKWebKit

## add Functional

- [Thread exit from an exception handler inside a WordLock or ParkingLot wait](../../../core/libs/prx/libSceNKWebKit/src/WtfParkingLot.cpp) (libSceNKWebKit) - `scePthreadExit` called by a handler that interrupted the wait takes the thread out of the queue, and a WordLock wake it had taken goes to the next waiter. Three short windows are not covered: the thread is queued but its exit cleanup is not registered yet; its parking mutex is locked but the cleanup does not know that yet; and the wait is over but the lock has not been tried again. An exit there can leave the entry queued, the mutex locked or a wake lost. When the exit abandons the frame with `longjmp`, the wait's data is not freed. What the console does in these cases is not measured.
