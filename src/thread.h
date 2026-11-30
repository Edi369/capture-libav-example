#pragma once

#include <windows.h>

struct Thread typedef Thread;
enum ThreadState typedef ThreadState;
struct ThreadManager typedef ThreadManager;
struct ThreadData typedef ThreadData;

typedef void (*ThreadFunction)(ThreadData* data);

enum ThreadState
{
    FLAG_STOPPED = 0 << 0,
    FLAG_RUNNING = 1 << 0,

    Created =    (0 << 1) | FLAG_STOPPED,
    Started =    (1 << 1) | FLAG_RUNNING,
    Running =    (2 << 1) | FLAG_RUNNING,
    Idle =       (3 << 1) | FLAG_RUNNING,
    Finished =   (4 << 1) | FLAG_STOPPED,
    Stopped =    (5 << 1) | FLAG_STOPPED,
    Terminated = (6 << 1) | FLAG_STOPPED,
};

struct ThreadData
{
    Thread* thread;
    ThreadState* state;
    bool should_stop;
    void* data;
    // size_t data_size;
};

struct Thread
{
    char* name;
    ThreadState state;
    ThreadFunction function_address;
    HANDLE hThread;
    ThreadData data;
};

struct ThreadManager
{
    Thread* threads;
    size_t thread_count;
};

DWORD WINAPI thread_helper(void* data);
Thread* thread_create(char* name);
bool thread_run(Thread* thread, ThreadFunction function_address, void* data);
void thread_wait(Thread* thread);
bool thread_stop(Thread* thread);
bool thread_running(Thread* thread);
void thread_terminate(Thread* thread);
void thread_free(Thread* thread);