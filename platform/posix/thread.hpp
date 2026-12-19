#pragma once
#include <pthread.h>

#include <exception>

#include <functional>
#include <memory>
#include <system_error>
#include <thread>
#include <utility>

namespace bscs {

// std::thread with a fixed 2 MiB stack. The default thread stack of the PS4 C library is far
// smaller than on a PC, and the core keeps 64 KiB file buffers and JSON parsing on the stack.
class Thread {
public:
    Thread() = default;
    template <class F>
    explicit Thread(F&& fn) {
        auto body = std::make_unique<std::function<void()>>(std::forward<F>(fn));
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, kStackBytes);
        int rc = pthread_create(&handle_, &attr, &Thread::run, body.get());
        pthread_attr_destroy(&attr);
        if (rc != 0) throw std::system_error(rc, std::generic_category(), "pthread_create");
        body.release();  // owned by the new thread from here
        joinable_ = true;
    }
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    Thread(Thread&& o) noexcept : handle_(o.handle_), joinable_(o.joinable_) { o.joinable_ = false; }
    Thread& operator=(Thread&& o) noexcept {
        if (joinable_) std::terminate();
        handle_ = o.handle_;
        joinable_ = o.joinable_;
        o.joinable_ = false;
        return *this;
    }
    ~Thread() {
        if (joinable_) std::terminate();
    }

    bool joinable() const { return joinable_; }
    void join() {
        pthread_join(handle_, nullptr);
        joinable_ = false;
    }
    void detach() {
        pthread_detach(handle_);
        joinable_ = false;
    }

private:
    static constexpr size_t kStackBytes = 2 * 1024 * 1024;
    static void* run(void* p) {
        std::unique_ptr<std::function<void()>> body(static_cast<std::function<void()>*>(p));
        (*body)();
        return nullptr;
    }
    pthread_t handle_{};
    bool joinable_ = false;
};

}  // namespace bscs
