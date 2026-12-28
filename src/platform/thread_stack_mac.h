#pragma once

#include <pthread.h>

// Every C++ file of a Mac build starts with this. A Mac's threads get a stack of 512 KB unless they ask for more, and
// std::thread can't ask, but it calls pthread_create from its header.
inline int CreateThreadWithRoom(pthread_t* thread, const pthread_attr_t* attributes, void* (*run)(void*), void* param)
{
    if (attributes)
        return ::pthread_create(thread, attributes, run, param);
    constexpr size_t kStackBytes = size_t{8} << 20;
    pthread_attr_t roomy;
    ::pthread_attr_init(&roomy);
    ::pthread_attr_setstacksize(&roomy, kStackBytes);
    const int result = ::pthread_create(thread, &roomy, run, param);
    ::pthread_attr_destroy(&roomy);
    return result;
}

#define pthread_create CreateThreadWithRoom
