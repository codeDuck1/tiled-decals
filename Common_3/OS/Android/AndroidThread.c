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

#ifdef __ANDROID__

#define _GNU_SOURCE // sched_setaffinity
#define __USE_GNU

#include <sched.h>
#include <semaphore.h>
#include <sys/prctl.h>
#include <sys/time.h>

#include "../../Utilities/Interfaces/ILog.h"
#include "../../Utilities/Interfaces/IThread.h"
#include "../Interfaces/IOperatingSystem.h"

#include "../../Utilities/Threading/UnixThreadID.h"

#include "../../Utilities/Interfaces/IMemory.h"

#define NSEC_PER_USEC 1000ull
#define USEC_PER_SEC  1000000ull
#define NSEC_PER_SEC  1000000000ull
#define NSEC_PER_MSEC 1000000ull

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
        struct timeval  now;
        struct timespec timeout;
        gettimeofday(&now, NULL);
        timeout.tv_sec = now.tv_sec + ms / 1000;        // seconds
        timeout.tv_nsec = now.tv_usec * NSEC_PER_USEC;  // current us to ns
        timeout.tv_nsec += (ms % 1000) * NSEC_PER_MSEC; // remainder to ns

        // distribute and wrap
        timeout.tv_sec += timeout.tv_nsec / (NSEC_PER_SEC);
        timeout.tv_nsec %= (NSEC_PER_SEC);

        pthread_cond_timedwait(&pCv->pHandle, mutexHandle, &timeout);
    }
}

void wakeOneConditionVariable(ConditionVariable* pCv) { pthread_cond_signal(&pCv->pHandle); }

void wakeAllConditionVariable(ConditionVariable* pCv) { pthread_cond_broadcast(&pCv->pHandle); }

bool initThreadSemaphore(ThreadSemaphore* sem, uint32_t initialCount, uint32_t maxCount)
{
    if (!sem)
        return false;

    if (sem_init((sem_t*)&sem->mHandle, 0, initialCount) != 0)
    {
        memset(&sem->mHandle, 0, sizeof(sem_t));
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
    sem_destroy((sem_t*)&sem->mHandle);
    memset(&sem->mHandle, 0, sizeof(sem_t));
}

void waitThreadSemaphore(ThreadSemaphore* sem, uint32_t count)
{
    if (!sem)
        return;

    for (uint32_t i = 0; i < count; i++)
    {
        if (sem_wait(&sem->mHandle) == -1)
            return;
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

        uint32_t remainingMs = msTimeout - (uint32_t)(elapsed / 1000);

        struct timespec ts;
        if (clock_gettime(CLOCK_REALTIME, &ts) == -1)
            return false;
        ts.tv_sec += remainingMs / 1000;
        ts.tv_nsec += (remainingMs % 1000) * 1000000;
        if (ts.tv_nsec >= 1000000000L)
        {
            ts.tv_sec += ts.tv_nsec / 1000000000L;
            ts.tv_nsec %= 1000000000L;
        }

        if (sem_timedwait(&sem->mHandle, &ts) == -1)
        {
            return false;
        }
        tfrg_atomic32_add_relaxed(&sem->mCurrentCount, -1);
    }
    return true;
}

void signalThreadSemaphore(ThreadSemaphore* sem, uint32_t count)
{
    if (!sem)
        return;

    // Atomically update mCurrentCount to ensure we do not exceed mMaxCount.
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
        sem_post(&sem->mHandle);
    }
}

static ThreadID mainThreadID = 0;

/*  void Thread::SetPriority(int priority)
{
      sched_param param;
      param.sched_priority = priority;
      pthread_setschedparam(pHandle, SCHED_OTHER, &param);
}*/

void setMainThread() { mainThreadID = getCurrentThreadID(); }

ThreadID getCurrentThreadID() { return getCurrentPthreadID(); }

void getCurrentThreadName(char* buffer, int buffer_size)
{
    // pthread_getname_np(pthread_self(), buffer, buffer_size);
    prctl(PR_GET_NAME, buffer); // Use this since pthread_getname is non portable for lower api versions
}

void setCurrentThreadName(const char* name)
{
    // pthread_setname_np(pthread_self(), name);
    prctl(PR_SET_NAME, name); // Use this since pthread_setname is non portable for lower api versions
}

bool isMainThread() { return getCurrentThreadID() == mainThreadID; }

void threadSleep(unsigned mSec) { usleep(mSec * 1000); }

// threading class (Static functions)
unsigned int getNumCPUCores(void)
{
    unsigned int ncpu;
    ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    return ncpu;
}

void* ThreadFunctionStatic(void* data)
{
    ThreadDesc item = *((ThreadDesc*)(data));
    tf_free(data);

    if (item.mThreadName[0] != 0)
        setCurrentThreadName(item.mThreadName);

    if (item.setAffinityMask)
    {
        size_t    affinityMaskSize = sizeof item.affinityMask;
        // We can't memcpy here, even when cpuset is exact copy of affinityMask.
        // By specs we should use CPU_SET macro family
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        for (uint64_t si = 0; si < affinityMaskSize; ++si)
        {
            uint8_t mask = *((uint8_t*)item.affinityMask + si);
            for (size_t bi = 0; bi < 8; ++bi)
            {
                if (mask & 1)
                    CPU_SET(si * 8 + bi, &cpuset);
                mask >>= 1;
            }
        }

        const int res = sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
        ASSERT(res == 0);
    }

    item.pFunc(item.pData);
    return 0;
}

bool initThread(ThreadDesc* pData, ThreadHandle* pHandle)
{
    // Copy the contents of ThreadDesc because if the variable is in the stack we might access corrupted data.
    ThreadDesc* pDataCopy = (ThreadDesc*)tf_malloc(sizeof(ThreadDesc));
    if (pDataCopy == NULL)
        return false;

    *pDataCopy = *pData;

    int res = pthread_create(pHandle, NULL, ThreadFunctionStatic, pDataCopy);
    if (res)
        tf_free(pDataCopy);
    return res == 0;
}

void joinThread(ThreadHandle handle)
{
    pthread_join(handle, NULL);
    handle = (ThreadHandle)NULL;
}

void detachThread(ThreadHandle handle) { pthread_detach(handle); }

#if defined(ENABLE_THREAD_PERFORMANCE_STATS)

int initPerformanceStats(PerformanceStatsFlags flags) { return -1; }

void updatePerformanceStats(void) {}

PerformanceStats getPerformanceStats(void)
{
    PerformanceStats ret = { { 0 } };
    for (uint32_t i = 0; i < getNumCPUCores(); i++)
        ret.mCoreUsagePercentage[i] = -1;
    return ret;
}

void exitPerformanceStats(void) {}
#endif // if ENABLE_THREAD_PERFORMANCE_STATS

#endif // if __ANDROID__
