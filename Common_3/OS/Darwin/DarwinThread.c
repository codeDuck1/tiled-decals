/*
 * Copyright (c) 2017-2025 The Forge Interactive Inc.
 *
 * This file is part of The-Forge
 * (see https://github.com/ConfettiFX/The-Forge).
 *
 * Licensed to the Apache Software Foundation (ASF) under one
 * or more contributor license agreements.  See the NOTICE file
 * distributed with this work for additional information
 * regarding copyright ownership.  The ASF licenses this file
 * to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance
 * with the License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
 */

#include "../../Application/Config.h"

#include <mach/clock.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <time.h>

#include "../../Utilities/Interfaces/ILog.h"
#include "../../Utilities/Interfaces/IThread.h"
#include "../Interfaces/IOperatingSystem.h"

#include "../../Utilities/Threading/UnixThreadID.h"

#include "../../Utilities/Interfaces/IMemory.h"

#if defined(ENABLE_THREAD_PERFORMANCE_STATS)
#include <mach/mach.h>
#include <mach/mach_host.h>
#include <mach/processor_info.h>

Mutex                  CPUUsageLock;
processor_info_array_t prevCpuInfo;
mach_msg_type_number_t numPrevCpuInfo;

#endif

void callOnce(CallOnceGuard* pGuard, CallOnceFn pFn) { pthread_once(pGuard, pFn); }

bool initMutex(Mutex* pMutex)
{
    pMutex->mSpinCount = MUTEX_DEFAULT_SPIN_COUNT;
    pMutex->pHandle = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    pthread_mutexattr_t attr;
    int                 status = pthread_mutexattr_init(&attr);
    status |= pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    status |= pthread_mutex_init(&pMutex->pHandle, &attr);
    status |= pthread_mutexattr_destroy(&attr);
    return status == 0;
}

void exitMutex(Mutex* pMutex) { pthread_mutex_destroy(&pMutex->pHandle); }

void acquireMutex(Mutex* pMutex)
{
    uint32_t count = 0;

    while (count < pMutex->mSpinCount && pthread_mutex_trylock(&pMutex->pHandle) != 0)
        ++count;

    if (count == pMutex->mSpinCount)
    {
        int r = pthread_mutex_lock(&pMutex->pHandle);
        UNREF_PARAM(r);
        ASSERT(r == 0 && "Mutex::Acquire failed to take the lock");
    }
}

bool tryAcquireMutex(Mutex* pMutex) { return pthread_mutex_trylock(&pMutex->pHandle) == 0; }

void releaseMutex(Mutex* pMutex) { pthread_mutex_unlock(&pMutex->pHandle); }

bool initConditionVariable(ConditionVariable* pCv)
{
    pCv->pHandle = (pthread_cond_t)PTHREAD_COND_INITIALIZER;
    int res = pthread_cond_init(&pCv->pHandle, NULL);
    ASSERT(res == 0);
    return res == 0;
}

void exitConditionVariable(ConditionVariable* pCv) { pthread_cond_destroy(&pCv->pHandle); }

void waitConditionVariable(ConditionVariable* pCv, Mutex* mutex, uint32_t ms)
{
    pthread_mutex_t* mutexHandle = (pthread_mutex_t*)&mutex->pHandle;

    if (ms == TIMEOUT_INFINITE)
    {
        pthread_cond_wait(&pCv->pHandle, mutexHandle);
    }
    else
    {
        struct timespec time;
        time.tv_sec = ms / 1000;                    // milliseconds to seconds
        time.tv_nsec = (ms % 1000) * NSEC_PER_MSEC; // remainder to nanoseconds

        pthread_cond_timedwait_relative_np(&pCv->pHandle, mutexHandle, &time);
    }
}

void wakeOneConditionVariable(ConditionVariable* pCv) { pthread_cond_signal(&pCv->pHandle); }

void wakeAllConditionVariable(ConditionVariable* pCv) { pthread_cond_broadcast(&pCv->pHandle); }

bool initThreadSemaphore(ThreadSemaphore* sem, uint32_t initialCount, uint32_t maxCount)
{
    if (!sem)
        return false;

    sem->mHandle = dispatch_semaphore_create(initialCount);
    if (sem->mHandle == NULL)
    {
        memset(&sem->mHandle, 0, sizeof(sem->mHandle));
        return false;
    }

    sem->mMaxCount = maxCount;
    tfrg_atomic32_store_relaxed(&sem->mCurrentCount, initialCount);
    return true;
}

void exitThreadSemaphore(ThreadSemaphore* sem)
{
    if (!sem)
        return;

#if !__has_feature(objc_arc)
    dispatch_release(sem->mHandle);
#endif
    sem->mHandle = NULL;
    memset(&sem->mHandle, 0, sizeof(sem->mHandle));
}

void waitThreadSemaphore(ThreadSemaphore* sem, uint32_t count)
{
    if (!sem)
        return;

    for (uint32_t i = 0; i < count; i++)
    {
        dispatch_semaphore_wait(sem->mHandle, DISPATCH_TIME_FOREVER);
        tfrg_atomic32_add_relaxed(&sem->mCurrentCount, -1);
    }
}

int64_t getUSec(bool);
bool    waitThreadSemaphoreTimeout(ThreadSemaphore* sem, uint32_t count, uint32_t msTimeout)
{
    if (!sem)
        return false;

    int64_t t0 = getUSec(false);
    int64_t usecTimeout = (int64_t)msTimeout * 1000;

    for (uint32_t i = 0; i < count; i++)
    {
        int64_t elapsed = getUSec(false) - t0;
        if (elapsed >= usecTimeout)
            return false;

        uint32_t        remainingMs = msTimeout - (uint32_t)(elapsed / 1000);
        // Convert remainingMs to nanoseconds for dispatch_time.
        dispatch_time_t timeout = dispatch_time(DISPATCH_TIME_NOW, (int64_t)remainingMs * 1000000LL);

        if (dispatch_semaphore_wait(sem->mHandle, timeout) != 0)
            return false;

        tfrg_atomic32_add_relaxed(&sem->mCurrentCount, -1);
    }
    return true;
}

void signalThreadSemaphore(ThreadSemaphore* sem, uint32_t count)
{
    if (!sem)
        return;

    uint32_t oldCount, newCount;
    do
    {
        oldCount = tfrg_atomic32_load_relaxed(&sem->mCurrentCount);
        newCount = oldCount + count;
        if (newCount > sem->mMaxCount)
        {
            return;
        }
    } while (tfrg_atomic32_cas_relaxed(&sem->mCurrentCount, oldCount, newCount) != oldCount);

    for (uint32_t i = 0; i < count; i++)
    {
        dispatch_semaphore_signal(sem->mHandle);
    }
}
static ThreadID mainThreadID;

/*  void Thread::SetPriority(int priority)
{
      sched_param param;
      param.sched_priority = priority;
      pthread_setschedparam(pHandle, SCHED_OTHER, &param);
}*/

void setMainThread(void) { mainThreadID = getCurrentThreadID(); }

ThreadID getCurrentThreadID(void) { return getCurrentPthreadID(); }

void getCurrentThreadName(char* buffer, int buffer_size) { pthread_getname_np(pthread_self(), buffer, buffer_size); }

void setCurrentThreadName(const char* name) { pthread_setname_np(name); }

bool isMainThread(void) { return getCurrentThreadID() == mainThreadID; }

void threadSleep(unsigned mSec) { usleep(mSec * 1000); }

// threading class (Static functions)
unsigned int getNumCPUCores(void)
{
    size_t       len;
    unsigned int ncpu;
    len = sizeof(ncpu);
    sysctlbyname("hw.ncpu", &ncpu, &len, NULL, 0);
    return ncpu;
}

void* ThreadFunctionStatic(void* data)
{
    ThreadDesc item = *((ThreadDesc*)(data));
    tf_free(data);

    if (item.mThreadName[0] != 0)
        setCurrentThreadName(item.mThreadName);

    // TODO: implement affinity mask, if Apple at some point allows to set it.

    item.pFunc(item.pData);
    return 0;
}

bool initThread(ThreadDesc* pData, ThreadHandle* pHandle)
{
    // Copy the contents of ThreadDesc because if the variable is in the stack we might access corrupted data.
    ThreadDesc* pDataCopy = (ThreadDesc*)tf_malloc(sizeof(ThreadDesc));
    *pDataCopy = *pData;

    int res = pthread_create(pHandle, NULL, ThreadFunctionStatic, pDataCopy);
    if (res)
        tf_free(pDataCopy);
    return res == 0;
}

void joinThread(ThreadHandle handle) { pthread_join(handle, NULL); }

void detachThread(ThreadHandle handle) { pthread_detach(handle); }

#if defined(ENABLE_THREAD_PERFORMANCE_STATS)

int initPerformanceStats(PerformanceStatsFlags flags)
{
    initMutex(&CPUUsageLock);
    processor_info_array_t cpuInfo;
    mach_msg_type_number_t numCpuInfo;

    natural_t     numCPUsU = 0U;
    kern_return_t err = host_processor_info(mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &numCPUsU, &cpuInfo, &numCpuInfo);

    if (err != KERN_SUCCESS)
        return -1;
    return 0;
}

void updatePerformanceStats(void) {}

PerformanceStats getPerformanceStats(void)
{
    PerformanceStats       ret = { { 0 } };
    processor_info_array_t cpuInfo;
    mach_msg_type_number_t numCpuInfo;

    natural_t     numCPUsU = 0U;
    kern_return_t err = host_processor_info(mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &numCPUsU, &cpuInfo, &numCpuInfo);

    if (err == KERN_SUCCESS)
    {
        acquireMutex(&CPUUsageLock);

        for (uint32_t i = 0; i < getNumCPUCores(); i++)
        {
            float inUse, total;

            if (prevCpuInfo)
            {
                inUse = ((cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_USER] - prevCpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_USER]) +
                         (cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_SYSTEM] - prevCpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_SYSTEM]) +
                         (cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_NICE] - prevCpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_NICE]));
                total = inUse + (cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_IDLE] - prevCpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_IDLE]);
            }
            else
            {
                inUse = cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_USER] + cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_SYSTEM] +
                        cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_NICE];
                total = inUse + cpuInfo[(CPU_STATE_MAX * i) + CPU_STATE_IDLE];
            }

            ret.mCoreUsagePercentage[i] = ((float)inUse / (float)total) * 100;

            if (ret.mCoreUsagePercentage[i] < 0)
                ret.mCoreUsagePercentage[i] = 0.0;
            else if (ret.mCoreUsagePercentage[i] > 100.0)
                ret.mCoreUsagePercentage[i] = 100.0;
        }

        releaseMutex(&CPUUsageLock);

        if (prevCpuInfo)
        {
            size_t prevCpuInfoSize = sizeof(integer_t) * numPrevCpuInfo;
            vm_deallocate(mach_task_self(), (vm_address_t)prevCpuInfo, prevCpuInfoSize);
        }

        prevCpuInfo = cpuInfo;
        numPrevCpuInfo = numCpuInfo;
    }

    return ret;
}

void exitPerformanceStats(void) {}

#endif // ENABLE_THREAD_PERFORMANCE_STATS
