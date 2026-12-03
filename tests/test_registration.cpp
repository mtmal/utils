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

// Self-checking tests for registration, notification and thread start/stop.
// Build with -fsanitize=address to catch dangling pointers. Returns non-zero on failure.

#include <atomic>
#include <cstdio>
#include <generic_listener.h>
#include <generic_talker.h>
#include <generic_thread.h>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAILED: %s (line %d)\n", #cond, __LINE__); ++failures; } } while (0)

class Talker;

class Listener : public GenericListener<int>
{
public:
    void update(const int& value) override
    {
        ++mCount;
        mLast = value;
        if (mTalkerToLeave)
        {
            // unregister from inside the notification loop
            unregisterFrom(reinterpret_cast<GenericTalker<int>*>(mTalkerToLeave));
            mTalkerToLeave = nullptr;
        }
    }
    int mCount = 0;
    int mLast = 0;
    void* mTalkerToLeave = nullptr;
};

class Talker : public GenericTalker<int>
{
public:
    void talk(const int value) { notifyListeners(value); }
    size_t size() const { return mItems.size(); }
};

class Worker : public GenericThread<Worker>
{
public:
    ~Worker() { stopThread(); }
    void* threadBody()
    {
        mSawRunning = isRunning();
        mEntered = true;
        while (isRunning())
        {
            sem_wait(&mSemaphore); // blocks until stopThread() posts
        }
        return nullptr;
    }
    std::atomic<bool> mSawRunning{false};
    std::atomic<bool> mEntered{false};
};

int main()
{
    // 1. Destroying a talker must unregister it from every listener.
    {
        Listener a, b, c;
        {
            Talker t;
            t.registerTo(&a);
            t.registerTo(&b);
            t.registerTo(&c);
        }
        Talker t2;
        t2.registerTo(&a);
        t2.registerTo(&b);
        t2.registerTo(&c);
        t2.talk(7);
        CHECK(a.mLast == 7 && b.mLast == 7 && c.mLast == 7);
    } // listeners destroyed after t2: would touch the dead talker if (1) is broken

    // 2. A listener unregistering inside update() must not skip or break the loop.
    {
        Talker t;
        Listener a, b, c;
        t.registerTo(&a);
        t.registerTo(&b);
        t.registerTo(&c);
        a.mTalkerToLeave = &t;
        t.talk(1);
        CHECK(a.mCount == 1 && b.mCount == 1 && c.mCount == 1);
        CHECK(t.size() == 2);
        t.talk(2);
        CHECK(a.mCount == 1 && b.mCount == 2 && c.mCount == 2);
    }

    // 3. Threads see isRunning() from their first instruction and wake up on stop.
    for (int i = 0; i < 200; ++i)
    {
        Worker w;
        CHECK(w.startThread());
        CHECK(!w.startThread());
        while (!w.mEntered) {}
        w.stopThread();
        CHECK(w.mSawRunning);
        CHECK(w.startThread());
        w.stopThread();
    }

    puts(failures ? "test_registration: FAILED" : "test_registration: OK");
    return failures ? 1 : 0;
}
