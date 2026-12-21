#pragma once

// While an object of this class lives, the whole process sees the console's real file system instead
// of the app sandbox: USB drives (/mnt/usbN) and the list of installed titles (/user/app) are outside
// the sandbox. Uses GoldHEN's call for homebrew; without GoldHEN nothing changes and ok() is false.
// "/data" is the same folder in both views; "/app0" exists only inside the sandbox, so keep the
// object short-lived and open no "/app0" file while one lives. One object at a time (a mutex waits).
class OutsideSandbox {
public:
    OutsideSandbox();
    ~OutsideSandbox();
    OutsideSandbox(const OutsideSandbox&) = delete;
    OutsideSandbox& operator=(const OutsideSandbox&) = delete;
    bool ok() const { return ok_; }

private:
    bool ok_ = false;
};
