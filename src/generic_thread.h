////////////////////////////////////////////////////////////////////////////////
// Copyright (C) 2023 Mateusz Malinowski
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <atomic>
#include <pthread.h>
#include <semaphore.h>

template <typename Derived>
class GenericThread
{
public:
    /**
     * Basic class constructor.
     */
    GenericThread() : mThread(0), mStarted(false)
    {
        pthread_mutex_init(&mMutex, nullptr);
        sem_init(&mSemaphore, 0, 0);
        mRun.store(false, std::memory_order_release);
    }

    /**
     * Class destructor that stops the thread. It does not call the thread cancellation nor process any thread-generated outputs.
     * @note derived classes should call stopThread() in their own destructor: when this base destructor
     * runs, the derived object (which threadBody() uses) is already destroyed.
     */
    virtual ~GenericThread()
    {
        stopThread(false);
        sem_destroy(&mSemaphore);
        pthread_mutex_destroy(&mMutex);
    }

    /**
     * Starts the thread.
     *  @return true if the thread was started, false if it failed or was already started
     *          (call stopThread() before starting it again).
     */
    bool startThread()
    {
        if (mStarted)
        {
            return false;
        }
        // Set the flag before the thread exists, so threadBody() never sees isRunning() == false
        // just because it was scheduled before this function returned.
        mRun.store(true, std::memory_order_release);
        mStarted = (0 == pthread_create(&mThread, nullptr, GenericThread::startThread, static_cast<Derived*>(this)));
        if (!mStarted)
        {
            mRun.store(false, std::memory_order_release);
        }
        return mStarted;
    }

    /**
     * Stops the thread and returns any data it may have created. It also posts mSemaphore once,
     * so a threadBody() blocked in sem_wait(&mSemaphore) wakes up and can see isRunning() == false.
     *  @param force a flag to indicate if the termination should be forced by cancelling the thread.
     *  @param[out] threadReturn if not nullptr, receives the value returned by the thread.
     *  @note when called from the thread itself it only clears the running flag and returns.
     */
    void stopThread(const bool force = false, void** threadReturn = nullptr)
    {
        mRun.store(false, std::memory_order_release);
        if (mStarted && pthread_equal(pthread_self(), mThread))
        {
            // Called from inside threadBody() (e.g. from a listener callback): a thread cannot
            // join itself, so only request the stop. The owner must call stopThread() again
            // from another thread to join it.
            return;
        }
        if (mStarted)
        {
            sem_post(&mSemaphore);
            if (force)
            {
                pthread_cancel(mThread);
            }
            pthread_join(mThread, threadReturn);
            mStarted = false;
            mThread = 0;
            // Drop any wake-up the thread did not consume, so a restart begins with a clean count.
            while (0 == sem_trywait(&mSemaphore))
            {
                ;
            }
        }
    }

    /**
     *  @return true if the thread is running.
     */
    inline bool isRunning() const
    {
        return mRun.load(std::memory_order_acquire);
    }

protected:
    /** Mutex for locking resources. */
    pthread_mutex_t mMutex;
    /** Semaphore for thread synchronisation. */
    sem_t mSemaphore;

private:
    /**
     * Starts the thread. @p instance needs to implement threadBody function.
     *  @param instance an instance of the derived class.
     *  @return thread return values.
     */
    static void* startThread(void* instance)
    {
        return static_cast<Derived*>(instance)->threadBody();
    }

    /** Pthread related to this class. */
    pthread_t mThread;
    /** A flag indicating if the thread is running. */
    std::atomic<bool> mRun;
    /** True between a successful startThread() and the matching stopThread(). */
    bool mStarted;
};
