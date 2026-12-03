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

#include <algorithm>
#include <vector>
#include "scoped_lock.h"


/**
 * A tool that handles registration between classes. Derived class registered to RegisterTo,
 * and vice versa. This enables for talker to register to listeners, or for listener to register
 * to talkers. As internally pointers to RegisterTo are stored in a vector, when the class goes
 * out of scope, it will notify all RegisterTo instances to remove itself from their respective
 * lists.
 */
template<typename Derived, typename RegisterTo>
class RegistrationBase
{
public:
    /**
     * Constructor which initialises recursive mutex.
     */
    RegistrationBase() : mNotifyDepth(0), mHasHoles(false), mSelf(nullptr)
    {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&mLock, &attr);
        pthread_mutexattr_destroy(&attr);
    }

    RegistrationBase(const RegistrationBase&) = delete;
    RegistrationBase& operator=(const RegistrationBase&) = delete;


    /**
     * Destructor that unregisters all RegisterTo instances from itself.
     * @note derived classes that can be notified from another thread should call unregisterAll()
     * in their own destructor, because by the time this base destructor runs the derived part
     * is already destroyed and a concurrent notification would call into a half-destroyed object.
     */
    virtual ~RegistrationBase()
    {
        unregisterAll();
        pthread_mutex_destroy(&mLock);
    }

    /**
     * Unregisters all items from this class (and this class from all items).
     */
    void unregisterAll()
    {
        std::vector<RegisterTo*> items;
        {
            ScopedLock lock(mLock);
            // Take the list out first: the handshake in item->unregisterFrom() calls back into
            // this->unregisterFrom(), which must not modify a vector we are iterating over.
            items.swap(mItems);
            mHasHoles = false;
        }
        for (RegisterTo* item : items)
        {
            if (nullptr != item)
            {
                item->unregisterFrom(mSelf);
            }
        }
    }

    /**
     * Registers an item to this class. Registration is done only 
     * if the @p item was not already registered.
     *  @param item a pointer to either talker or listener.
     */
    void registerTo(RegisterTo* item)
    {
        ScopedLock lock(mLock);
        if (std::find(mItems.begin(), mItems.end(), item) == mItems.end())
        {
            // Remember our derived address while the object is fully alive: in the destructor
            // the dynamic type is already the base, so we must not downcast there.
            mSelf = static_cast<Derived*>(this);
            mItems.push_back(item);
            // handshake. Make sure item knows we are registering.
            item->registerTo(static_cast<Derived*>(this));
        }
    }

    /**
     * Unregisters an item from this class. Unregistration is done only if
     * the @p item was already registered.
     *  @param item a pointer to either talker or listener.
     */
    void unregisterFrom(RegisterTo* item)
    {
        ScopedLock lock(mLock);
        auto it = std::find(mItems.begin(), mItems.end(), item);
        if (it != mItems.end())
        {
            if (mNotifyDepth > 0)
            {
                // We are inside a notification loop (e.g. a listener unregistering from its own
                // update()). Erasing would invalidate the loop, so leave a hole and compact later.
                *it = nullptr;
                mHasHoles = true;
            }
            else
            {
                mItems.erase(it);
            }
            // handshake. Make sure item knows we are unregistering.
            item->unregisterFrom(static_cast<Derived*>(this));
        }
    }

protected:
    /** The list of items registered to this class. */
    std::vector<RegisterTo*> mItems;
    /** Lock for accessing the list of items. */
    mutable pthread_mutex_t mLock;
    /** Depth of nested notification loops currently iterating over mItems (guarded by mLock). */
    mutable int mNotifyDepth;
    /** True if mItems contains nullptr entries left by unregistration during notification. */
    mutable bool mHasHoles;
    /** This object as Derived*, captured on registration (see registerTo). */
    Derived* mSelf;

    /**
     * Removes nullptr entries left by unregistration during a notification loop.
     * Must be called with mLock held and only when mNotifyDepth is zero.
     */
    void compactItems() const
    {
        if (mHasHoles)
        {
            std::vector<RegisterTo*>& items = const_cast<std::vector<RegisterTo*>&>(mItems);
            items.erase(std::remove(items.begin(), items.end(), nullptr), items.end());
            mHasHoles = false;
        }
    }
};
