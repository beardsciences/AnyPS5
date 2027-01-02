#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParkingLotExports.hpp"
#include "prx/libSceNKWebKit/include/WtfPrintStreamExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadFlagsExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#ifdef __linux__
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

namespace {

using namespace NKWebKit::WtfAbi;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

Thread& Current() {
    return *_ZN3WTF6Thread20initializeCurrentTLSEv();
}

unsigned CountOf(const Thread& thread) {
    return std::atomic_ref(const_cast<Thread&>(thread).refCount).load();
}

struct GroupControl {
    LibcxxWeakCount count;
    int groupDestructions;
    int controlDestructions;
    ThreadGroup group;
};

void APS5_VABI GroupZeroShared(LibcxxWeakCount* self) {
    auto* control = reinterpret_cast<GroupControl*>(self);
    ++control->groupDestructions;
    _ZN3WTF11ThreadGroupD2Ev(&control->group);
}

void APS5_VABI GroupZeroWeak(LibcxxWeakCount* self) {
    ++reinterpret_cast<GroupControl*>(self)->controlDestructions;
}

const std::array<const void*, 5> groupControlVtable{nullptr, nullptr, reinterpret_cast<const void*>(GroupZeroShared), nullptr, reinterpret_cast<const void*>(GroupZeroWeak)};

void InitializeGroup(GroupControl& control) {
    control.count = {groupControlVtable.data(), 0, 1};
    control.group = {};
    control.group.weakSelf = &control.group;
    control.group.weakControl = &control.count;
}

void ReleaseGroup(GroupControl& control) {
    if (std::atomic_ref(control.count.sharedOwners).fetch_sub(1) != 0) return;
    GroupZeroShared(&control.count);
    _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&control.count);
}

std::vector<Thread*> Members(const ThreadGroup& group) {
    std::vector<Thread*> members;
    const ThreadGroupMember* previous = nullptr;
    for (const ThreadGroupMember* member = group.head; member; member = member->next) {
        Require(member->previous == previous);
        previous = member;
        members.push_back(member->thread);
    }
    Require(group.tail == previous);
    return members;
}

void RunInThread(std::atomic<int>& stage, Thread*& published) {
    published = &Current();
    stage = 1;
    stage.notify_all();
    stage.wait(1);
}

struct Worker {
    std::atomic<int> stage{0};
    Thread* thread{nullptr};
    std::thread host;

    Worker() : host([this] { RunInThread(stage, thread); }) { stage.wait(0); }
    void Finish() {
        stage = 2;
        stage.notify_all();
        host.join();
    }
};

template<typename Layout>
void TestCurrentThread() {
    int local = 0;
    Thread& thread = Current();
    Require(thread.refCount == 1);
    Require(thread.joinableState == JoinableState::Joinable);
    Require(thread.flags == 0);
    Require(thread.handle == pthread_self_nid_postfix());
    auto& programThread = reinterpret_cast<Layout&>(thread);
    const auto address = reinterpret_cast<std::uintptr_t>(&local);
    Require(reinterpret_cast<std::uintptr_t>(thread.stack.m_origin) > address);
    Require(reinterpret_cast<std::uintptr_t>(thread.stack.m_bound) < address);
    Require(programThread.state.savedLastStackTop == thread.stack.m_origin);
    Require(programThread.state.currentAtomStringTable == &programThread.state.defaultAtomStringTable);
    Require(_ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(&thread));
    Require(!_ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(nullptr));
    Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(&thread) == 0);
    Require(_ZN3WTF6Thread6signalEi(&thread, 0));
    Require(!_ZN3WTF6Thread6signalEi(&thread, 1000));

    Worker worker;
    if constexpr (requires { programThread.uid; }) {
        Require(programThread.uid != 0);
        Require(reinterpret_cast<Layout*>(worker.thread)->uid > programThread.uid);
    }
    Require(worker.thread->handle != thread.handle);
    Require(!_ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(worker.thread));
    Require(_ZN3WTF6Thread6signalEi(worker.thread, 0));
    worker.Finish();
}

void TestFlagsLiveInTheObject(unsigned gcTypeShift) {
    Thread& thread = Current();
    Require(!_ZN3WTF6Thread27exchangeIsCompilationThreadEb(true));
    const auto byteAt = [&](std::size_t offset) { return reinterpret_cast<const std::uint8_t*>(&thread)[offset]; };
    Require(byteAt(5) == 0x08);
    _ZN3WTF6Thread16registerGCThreadENS_12GCThreadTypeE(GCThreadType::Helper);
    Require(byteAt(5) == (0x08 | 2 << gcTypeShift));
    _ZN3WTF6Thread16registerGCThreadENS_12GCThreadTypeE(static_cast<GCThreadType>(7));
    Require(byteAt(4) == 0 && byteAt(5) == (0x08 | 3 << gcTypeShift) && byteAt(6) == 0);
    thread.flags = static_cast<std::uint8_t>(1 << gcTypeShift);
    Require(!_ZN3WTF19isCompilationThreadEv());
    Require(_ZN3WTF6Thread13mayBeGCThreadEv());
    thread.flags = static_cast<std::uint8_t>(~(3 << gcTypeShift));
    Require(!_ZN3WTF6Thread13mayBeGCThreadEv());
    thread.flags = 0;
}

void TestDump() {
    Thread& thread = Current();
    NKWebKit::WtfDumpAbi::StringPrintStream out;
    _ZNK3WTF6Thread4dumpERNS_11PrintStreamE(&thread, &out);
    char expected[64];
    std::snprintf(expected, sizeof(expected), "Thread:%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(&thread)));
    Require(std::strcmp(out.buffer, expected) == 0 || std::string(out.buffer) == std::string("Thread:0x") + (expected + 7));
}

void TestPriority() {
    Thread& thread = Current();
    int policy = 0;
    KernelSchedParam before{};
    Require(pthread_getschedparam_nid_postfix(thread.handle, &policy, &before) == 0);
    KernelSchedParam after{};
    _ZN3WTF6Thread14changePriorityEi(&thread, 3);
    Require(pthread_getschedparam_nid_postfix(thread.handle, &policy, &after) == 0);
    Require(after.sched_priority == before.sched_priority + 3);
    _ZN3WTF6Thread14changePriorityEi(&thread, 100000);
    Require(pthread_getschedparam_nid_postfix(thread.handle, &policy, &after) == 0);
    Require(after.sched_priority == before.sched_priority + 3);
    _ZN3WTF6Thread14changePriorityEi(&thread, -3);
    Require(pthread_getschedparam_nid_postfix(thread.handle, &policy, &after) == 0);
    Require(after.sched_priority == before.sched_priority);
}

std::atomic<int> guestThreadRuns{0};
Thread* guestThreadObject = nullptr;

void* APS5_VABI GuestThread_nid_no_patch(void* argument) {
    guestThreadObject = &Current();
    std::atomic_ref(guestThreadObject->refCount).fetch_add(1);
    guestThreadRuns.fetch_add(1);
    guestThreadRuns.notify_all();
    if (argument) static_cast<std::atomic<int>*>(argument)->wait(0);
    return nullptr;
}

void TestWaitForCompletion(std::uint8_t exitFlags, std::uint8_t unregistered) {
    std::atomic<int> gate{0};
    guestThreadRuns = 0;
    Pthread handle{};
    Require(pthread_create_nid_postfix(&handle, nullptr, GuestThread_nid_no_patch, &gate) == 0);
    guestThreadRuns.wait(0);
    Thread* thread = guestThreadObject;
    Require(CountOf(*thread) == 2);
    Require(thread->handle == handle);
    gate = 1;
    gate.notify_all();
    Require(_ZN3WTF6Thread17waitForCompletionEv(thread) == 0);
    Require(CountOf(*thread) == 1);
    Require(reinterpret_cast<const std::uint8_t*>(thread)[5] == exitFlags && reinterpret_cast<const std::uint8_t*>(thread)[6] == unregistered);
    Require(thread->joinableState == JoinableState::Joinable);
    Require(!_ZN3WTF6Thread6signalEi(thread, 0));
    GroupControl late{};
    InitializeGroup(late);
    Require(_ZN3WTF11ThreadGroup3addERNS_6ThreadE(&late.group, thread) == ThreadGroupAddResult::NotAdded);
    Require(Members(late.group).empty());
    ReleaseGroup(late);
    Require(late.controlDestructions == 1);
    _ZN3WTF6ThreadD1Ev(thread);
    _ZN3WTF8fastFreeEPv(thread);
}

struct CountedClientData {
    ThreadClientData base;
    Thread* owner;
    int deletions;
    bool deletedOnItsThread;
};

void APS5_VABI DeleteClientData(ThreadClientData* self) {
    auto& data = *reinterpret_cast<CountedClientData*>(self);
    ++data.deletions;
    data.deletedOnItsThread = _ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(data.owner);
}

constexpr ThreadClientDataVtable clientDataVtable{nullptr, DeleteClientData};

void TestClientData() {
    CountedClientData owned{{&clientDataVtable, 1}, nullptr, 0, false};
    CountedClientData shared{{&clientDataVtable, 2}, nullptr, 0, false};
    for (CountedClientData* data : {&owned, &shared}) {
        std::thread([data] {
            data->owner = &Current();
            reinterpret_cast<Thread616*>(data->owner)->clientData = &data->base;
        }).join();
    }
    Require(owned.deletions == 1 && owned.deletedOnItsThread);
    Require(shared.deletions == 0 && shared.base.refCount == 1);

    Thread616 thread{};
    thread.clientData = &shared.base;
    _ZN3WTF6ThreadD1Ev(&thread.thread);
    Require(shared.deletions == 1);
}

void TestDetach() {
    std::atomic<int> gate{0};
    guestThreadRuns = 0;
    Pthread handle{};
    Require(pthread_create_nid_postfix(&handle, nullptr, GuestThread_nid_no_patch, &gate) == 0);
    guestThreadRuns.wait(0);
    Thread* thread = guestThreadObject;
    _ZN3WTF6Thread6detachEv(thread);
    Require(thread->joinableState == JoinableState::Detached);
    Require(_ZN3WTF6Thread17waitForCompletionEv(thread) != 0);
    Require(thread->joinableState == JoinableState::Joined);
    gate = 1;
    gate.notify_all();
    while (CountOf(*thread) != 1) std::this_thread::yield();
    _ZN3WTF6Thread6detachEv(thread);
    Require(thread->joinableState == JoinableState::Joined);
    _ZN3WTF6ThreadD2Ev(thread);
    _ZN3WTF8fastFreeEPv(thread);
}

void TestThreadGroup() {
    GroupControl first{};
    GroupControl second{};
    InitializeGroup(first);
    InitializeGroup(second);
    Thread& self = Current();
    Worker worker;
    Require(_ZN3WTF11ThreadGroup3addERNS_6ThreadE(&first.group, &self) == ThreadGroupAddResult::NewlyAdded);
    Require(_ZN3WTF11ThreadGroup3addERNS_6ThreadE(&first.group, &self) == ThreadGroupAddResult::AlreadyAdded);
    Require(_ZN3WTF11ThreadGroup3addERNS_6ThreadE(&first.group, worker.thread) == ThreadGroupAddResult::NewlyAdded);
    Require(_ZN3WTF11ThreadGroup3addERKNS_14AbstractLockerERNS_6ThreadE(&second.group, nullptr, worker.thread) == ThreadGroupAddResult::NewlyAdded);
    Require((Members(first.group) == std::vector<Thread*>{&self, worker.thread}));
    Require(CountOf(self) == 2);
    Require(CountOf(*worker.thread) == 3);
    Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(&self) == 1);
    Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(worker.thread) == 2);
    Require(first.count.weakOwners == 3);
    Require(second.count.weakOwners == 2);

    ReleaseGroup(second);
    Require(second.groupDestructions == 1);
    Require(second.controlDestructions == 1);
    Require(CountOf(*worker.thread) == 2);
    Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(worker.thread) == 1);

    worker.Finish();
    Require((Members(first.group) == std::vector<Thread*>{&self}));
    Require(first.count.weakOwners == 2);
    Require(first.count.sharedOwners == 0);

    ReleaseGroup(first);
    Require(first.groupDestructions == 1);
    Require(first.controlDestructions == 1);
    Require(CountOf(self) == 1);
    Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(&self) == 0);

    bool faulted = false;
    ThreadGroup unshared{};
    try {
        _ZN3WTF11ThreadGroup3addERNS_6ThreadE(&unshared, &self);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted);
}

void TestManyGroupsPerThread() {
    std::vector<GroupControl> groups(100);
    Thread& self = Current();
    for (std::size_t index = 0; index < groups.size(); ++index) {
        InitializeGroup(groups[index]);
        Require(_ZN3WTF11ThreadGroup3addERNS_6ThreadE(&groups[index].group, &self) == ThreadGroupAddResult::NewlyAdded);
        Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(&self) == index + 1);
    }
    for (std::size_t index = 0; index < groups.size(); ++index) {
        ReleaseGroup(groups[index]);
        Require(groups[index].controlDestructions == 1);
        Require(_ZN3WTF6Thread20numberOfThreadGroupsEv(&self) == groups.size() - index - 1);
    }
    Require(CountOf(self) == 1);
}

void TestThreadsLeavingWhileGroupsDie() {
    constexpr int Rounds = 100;
    constexpr int ThreadCount = 6;
    for (int round = 0; round < Rounds; ++round) {
        GroupControl control{};
        InitializeGroup(control);
        std::atomic<int> added{0};
        std::vector<std::thread> threads;
        for (int index = 0; index < ThreadCount; ++index) {
            threads.emplace_back([&] {
                Require(_ZN3WTF11ThreadGroup3addERNS_6ThreadE(&control.group, &Current()) == ThreadGroupAddResult::NewlyAdded);
                added.fetch_add(1);
                added.notify_all();
            });
        }
        for (int seen = 0; seen < ThreadCount / (round % 3 + 1); seen = added) added.wait(seen);
        if (round % 2) {
            for (int seen = added; seen < ThreadCount; seen = added) added.wait(seen);
            ReleaseGroup(control);
        }
        for (auto& thread : threads) thread.join();
        if (!(round % 2)) {
            Require(!control.group.head && control.count.weakOwners == 1);
            ReleaseGroup(control);
        }
        Require(control.groupDestructions == 1);
        Require(control.controlDestructions == 1);
    }
}

struct ExitWaits {
    WordLock lock{1};
    std::atomic<bool> parks{false};
};

bool APS5_VABI MayPark_nid_no_patch(void*) {
    return true;
}

void APS5_VABI BeforePark_nid_no_patch(void* argument) {
    static_cast<ExitWaits*>(argument)->parks = true;
}

void WaitForBothLocks(ExitWaits& waits) {
    _ZN3WTF8WordLock8lockSlowEv(&waits.lock);
    const ValidationLambda validation{&MayPark_nid_no_patch, &waits};
    const BeforeSleepLambda beforeSleep{&BeforePark_nid_no_patch, &waits};
    const WTF::TimeWithDynamicClockType never{std::numeric_limits<double>::infinity(), WTF::ClockType::Wall};
    Require(_ZN3WTF10ParkingLot21parkConditionallyImplEPKvRKNS_12ScopedLambdaIFbvEEERKNS3_IFvvEEERKNS_24TimeWithDynamicClockTypeE(&waits, &validation, &beforeSleep, &never).wasUnparked);
}

void APS5_VABI WaitOnceMore_nid_no_patch(void* argument) {
    std::vector<std::vector<unsigned char>> reusedMemory;
    for (std::size_t size = 16; size <= 512; size += 8) {
        for (int index = 0; index < 20; ++index) reusedMemory.emplace_back(size, static_cast<unsigned char>(0x55));
    }
    WaitForBothLocks(*static_cast<ExitWaits*>(argument));
}

void WakeFromBothLocks(ExitWaits& waits) {
    while (!(std::atomic_ref(waits.lock.word).load() & ~std::uintptr_t{3})) std::this_thread::yield();
    _ZN3WTF8WordLock10unlockSlowEv(&waits.lock);
    while (!waits.parks.exchange(false)) std::this_thread::yield();
    Require(std::atomic_ref(waits.lock.word).load() == 1);
    Require(_ZN3WTF10ParkingLot9unparkOneEPKv(&waits).didUnparkThread);
}

void TestWaitsInAThreadKeyDestructor() {
    PthreadKey key{};
    Require(pthread_key_create_nid_postfix(&key, reinterpret_cast<pthread_key_destructor_func_t>(WaitOnceMore_nid_no_patch)) == 0);
    ExitWaits waits;
    std::thread thread([&] {
        Require(pthread_setspecific_nid_postfix(key, &waits) == 0);
        WaitForBothLocks(waits);
    });
    WakeFromBothLocks(waits);
    WakeFromBothLocks(waits);
    thread.join();
    Require(pthread_key_delete_nid_postfix(key) == 0);
}

constexpr int SigUsr1 = 30;

std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};

void Await(const std::atomic<bool>& flag) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!flag) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void APS5_VABI ExitFromHandler_nid_no_patch(int, void*) {
    handlerEntered = true;
    while (!handlerMayExit) std::this_thread::yield();
    scePthreadExit(nullptr);
}

struct WordLockWaiter {
    WordLock& lock;
    std::atomic<bool> isLocking{false};
    std::atomic<bool> hasLock{false};
};

void* APS5_VABI LockAndUnlock_nid_no_patch(void* argument) {
    auto& waiter = *static_cast<WordLockWaiter*>(argument);
    waiter.isLocking = true;
    _ZN3WTF8WordLock8lockSlowEv(&waiter.lock);
    waiter.hasLock = true;
    _ZN3WTF8WordLock10unlockSlowEv(&waiter.lock);
    return nullptr;
}

std::uintptr_t QueuedOn(const WordLock& lock) {
    return std::atomic_ref(const_cast<WordLock&>(lock).word).load() & ~std::uintptr_t{3};
}

bool IsAsleepInAWait(Pthread thread) {
#ifdef _WIN32
    return thread->waitCount.load() > 0;
#elif defined(__APPLE__)
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    Require(thread_info(thread->hostMachThread, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) == KERN_SUCCESS);
    return info.run_state == TH_STATE_WAITING;
#else
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/self/task/%d/syscall", thread->hostTid);
    const int descriptor = ::open(path, O_RDONLY | O_CLOEXEC);
    Require(descriptor >= 0);
    char text[32]{};
    const ssize_t length = ::read(descriptor, text, sizeof(text) - 1);
    ::close(descriptor);
    Require(length > 0);
    long number = -1;
    return std::sscanf(text, "%ld", &number) == 1 && number == SYS_futex;
#endif
}

void AwaitQueued(const WordLockWaiter& waiter, Pthread thread) {
    Await(waiter.isLocking);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!IsAsleepInAWait(thread)) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
}

Pthread StartWaiter(WordLockWaiter& waiter) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, LockAndUnlock_nid_no_patch, &waiter, "waiter") == 0);
    AwaitQueued(waiter, thread);
    return thread;
}

struct ClearsSanitizerStackMarks {
    ~ClearsSanitizerStackMarks() {
        try {
            throw 0;
        } catch (int) {
        }
    }
};

enum class ExitMoment { First, Middle, Last, Alone, Woken };

void TestExitInAWordLockWait(ExitMoment moment, bool isHostThread) {
    handlerEntered = false;
    handlerMayExit = false;
    WordLock lock{1};
    WordLockWaiter leaving{lock};
    WordLockWaiter staying{lock};
    WordLockWaiter late{lock};
    Pthread stayingThread = nullptr;
    Pthread lateThread = nullptr;
    if (moment == ExitMoment::Middle || moment == ExitMoment::Last) stayingThread = StartWaiter(staying);
    Pthread leavingThread = nullptr;
    std::thread host;
    if (isHostThread) {
        std::atomic<Pthread> self{nullptr};
        host = std::thread([&] {
            self = scePthreadSelf();
            static_cast<void>(HostThreadLocal<ClearsSanitizerStackMarks, ClearsSanitizerStackMarks>());
            LockAndUnlock_nid_no_patch(&leaving);
        });
        while (!(leavingThread = self)) std::this_thread::yield();
        AwaitQueued(leaving, leavingThread);
    } else {
        leavingThread = StartWaiter(leaving);
    }
    if (moment == ExitMoment::First || moment == ExitMoment::Woken) stayingThread = StartWaiter(staying);
    if (moment == ExitMoment::Middle) lateThread = StartWaiter(late);
    Require(sceKernelRaiseException(leavingThread, SigUsr1) == 0);
    Await(handlerEntered);
    if (moment == ExitMoment::Woken) _ZN3WTF8WordLock10unlockSlowEv(&lock);
    handlerMayExit = true;
    if (isHostThread) host.join();
    else Require(scePthreadJoin(leavingThread, nullptr) == 0);
    Require(!leaving.hasLock);
    if (moment != ExitMoment::Woken) {
        Require(!staying.hasLock);
        Require((QueuedOn(lock) != 0) == (stayingThread != nullptr));
        if (!lateThread) lateThread = StartWaiter(late);
        _ZN3WTF8WordLock10unlockSlowEv(&lock);
    }
    if (stayingThread) {
        Await(staying.hasLock);
        Require(scePthreadJoin(stayingThread, nullptr) == 0);
    }
    if (lateThread) {
        Await(late.hasLock);
        Require(scePthreadJoin(lateThread, nullptr) == 0);
    }
    Require(std::atomic_ref(lock.word).load() == 0);
}

void TestExitsInWordLockWaits() {
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(ExitFromHandler_nid_no_patch)) == 0);
    for (const ExitMoment moment : {ExitMoment::First, ExitMoment::Middle, ExitMoment::Last, ExitMoment::Alone, ExitMoment::Woken}) {
        TestExitInAWordLockWait(moment, false);
#ifndef _WIN32
        TestExitInAWordLockWait(moment, true);
#endif
    }
}

void TestCountingLock() {
    constexpr int ThreadCount = 4;
    constexpr int Rounds = 4000;
    std::uint32_t word = 0;
    unsigned guarded = 0;
    std::vector<std::thread> threads;
    for (int index = 0; index < ThreadCount; ++index) {
        threads.emplace_back([&] {
            for (int round = 0; round < Rounds; ++round) {
                _ZN3WTF12CountingLock8lockSlowEv(&word);
                ++guarded;
                _ZN3WTF12CountingLock10unlockSlowEv(&word);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(guarded == ThreadCount * Rounds);
    Require((word & 3) == 0);
    Require(word >= 4 && (word >> 2) <= ThreadCount * Rounds);
    word = 0x1230;
    _ZN3WTF12CountingLock8lockSlowEv(&word);
    Require(word == 0x1235);
    _ZN3WTF12CountingLock10unlockSlowEv(&word);
    Require(word == 0x1234);
}

}

template<typename Layout>
void TestLayout(std::uint32_t sdkVersion, unsigned gcTypeShift, std::uint8_t exitFlags, std::uint8_t unregistered) {
    ProgramSdk::Use(sdkVersion);
    std::thread([=] {
        TestCurrentThread<Layout>();
        TestFlagsLiveInTheObject(gcTypeShift);
        TestWaitForCompletion(exitFlags, unregistered);
        TestDetach();
        TestThreadGroup();
        if constexpr (std::is_same_v<Layout, Thread616>) TestClientData();
    }).join();
}

int main() {
    ProgramSdk::Install();
    TestLayout<Thread610>(ProgramSdk::Sdk300, 4, 0x07, 1);
    TestLayout<Thread613>(ProgramSdk::Sdk800, 4, 0x07, 1);
    TestLayout<Thread616>(ProgramSdk::Sdk900, 6, 0x17, 0);
    TestDump();
    TestPriority();
    TestManyGroupsPerThread();
    TestThreadsLeavingWhileGroupsDie();
    TestWaitsInAThreadKeyDestructor();
    TestExitsInWordLockWaits();
    TestCountingLock();
    std::printf("WTF thread tests passed\n");
    return 0;
}
