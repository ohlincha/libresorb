#pragma once
// A virtual serial cable for the tests: two pseudo-terminals, a thread that passes on what each end sends, and the
// ends as the files `a` and `b`. Destroyed = pulled out: both ends hang up. Linux and macOS; ok() is false on Windows.
#include <QByteArray>
#include <QFile>
#include <QString>

#ifdef Q_OS_UNIX
#include <atomic>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <termios.h>
#include <thread>
#include <unistd.h>

class VirtualCable {
public:
    VirtualCable(const QString& a, const QString& b) {
        m_ok = end(0, a) && end(1, b);
        if (m_ok) m_thread = std::thread([this] { run(); });
    }
    ~VirtualCable() {
        m_stop = true;
        if (m_thread.joinable()) m_thread.join();
        for (int i = 0; i < 2; ++i) {
            if (!m_link[i].isEmpty()) ::unlink(m_link[i].constData());
            if (m_slave[i] >= 0) ::close(m_slave[i]);
            if (m_master[i] >= 0) ::close(m_master[i]);
        }
    }
    VirtualCable(const VirtualCable&) = delete;
    VirtualCable& operator=(const VirtualCable&) = delete;
    static bool available() { return true; }
    bool ok() const { return m_ok; }

private:
    bool end(int i, const QString& link) {
        const int m = m_master[i] = ::posix_openpt(O_RDWR | O_NOCTTY);
        if (m < 0 || ::grantpt(m) != 0 || ::unlockpt(m) != 0) return false;
        const QByteArray name = ::ptsname(m);
        // held open here: the raw mode stays, and the other side need not be open yet
        m_slave[i] = ::open(name.constData(), O_RDWR | O_NOCTTY);
        termios t;
        if (m_slave[i] < 0 || ::tcgetattr(m_slave[i], &t) != 0) return false;
        ::cfmakeraw(&t);
        if (::tcsetattr(m_slave[i], TCSANOW, &t) != 0) return false;
        for (int fd : {m, m_slave[i]}) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(m, F_SETFL, ::fcntl(m, F_GETFL) | O_NONBLOCK);
        const QByteArray path = QFile::encodeName(link);
        ::unlink(path.constData());
        if (::symlink(name.constData(), path.constData()) != 0) return false;
        m_link[i] = path;
        return true;
    }
    void run() {
        QByteArray waiting[2];   // for end i, not taken yet
        while (!m_stop) {
            pollfd p[2];
            for (int i = 0; i < 2; ++i) p[i] = {m_master[i], short(POLLIN | (waiting[i].isEmpty() ? 0 : POLLOUT)), 0};
            if (::poll(p, 2, 10) <= 0) continue;
            for (int i = 0; i < 2; ++i) {
                char buf[4096];
                const ssize_t n = (p[i].revents & POLLIN) ? ::read(m_master[i], buf, sizeof buf) : 0;
                if (n > 0) waiting[1 - i].append(buf, int(n));
            }
            for (int i = 0; i < 2; ++i) {
                if (waiting[i].isEmpty()) continue;
                const ssize_t n = ::write(m_master[i], waiting[i].constData(), size_t(waiting[i].size()));
                if (n > 0) waiting[i].remove(0, int(n));
            }
        }
    }
    int m_master[2] = {-1, -1}, m_slave[2] = {-1, -1};
    QByteArray m_link[2];
    bool m_ok = false;
    std::atomic_bool m_stop{false};
    std::thread m_thread;
};
#else
class VirtualCable {
public:
    VirtualCable(const QString&, const QString&) {}
    static bool available() { return false; }
    bool ok() const { return false; }
};
#endif
