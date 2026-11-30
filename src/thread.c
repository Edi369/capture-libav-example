//
// Created by edi on 27/11/2026.
//

#include <stdio.h>

#include "thread.h"

DWORD WINAPI thread_helper(void* data)
{
    ThreadData* thread_data = data;
    *thread_data->state = Running;
    thread_data->thread->function_address(thread_data);
    thread_data->thread->state = Finished;
}

Thread* thread_create(char* name)
{
    Thread* thread = malloc(sizeof(Thread));

    thread->name = malloc(strlen(name) + 1);
    strcpy(thread->name, name);

    thread->state = Created;

    thread->hThread = nullptr;

    thread->data.thread = thread;
    thread->data.state = &thread->state;

    return thread;
}

bool thread_run(Thread* thread, ThreadFunction function_address, void* data)
{
    if (thread_running(thread))
    {
        fprintf(stderr, "[ERROR] [THREAD] Thread %s is already running some code.\n", thread->name);
        return false;
    }

    thread->function_address = function_address;
    thread->state = Started;

    thread->data.should_stop = false;
    thread->data.data = data;

    thread->hThread = CreateThread(nullptr, 0, thread_helper, &thread->data, 0, nullptr);
}

bool thread_stop(Thread* thread)
{
    thread->data.should_stop = true;
}

bool thread_running(Thread* thread)
{
    if (thread->hThread == nullptr) return false;
    return (thread->state & FLAG_RUNNING) != 0;
}

void thread_wait(Thread* thread)
{
    if (!thread_running(thread)) return;
    WaitForSingleObject(thread->hThread, 1000);
}

void thread_terminate(Thread* thread)
{
    if (thread->hThread == nullptr) return;

    TerminateThread(thread->hThread, 0);
    CloseHandle(thread->hThread);
    thread->hThread = nullptr;
    thread->state = Terminated;
}

void thread_free(Thread* thread)
{
    // thread_terminate(thread);
    CloseHandle(thread->hThread);
    free(thread->name);
    free(thread);
}

