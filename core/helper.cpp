#include "core/helper.h"

#include <fcntl.h>
#include <linux/landlock.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <QFile>
#include <QStandardPaths>
#include <cerrno>
#include <vector>

#include "core/fsutil.h"

namespace core {

QByteArray findHelper(const char* name) { return QFile::encodeName(QStandardPaths::findExecutable(QString::fromLatin1(name))); }

// Everything that changes files is forbidden, except files, folders and links in
// `folder`. Pipes and devices are not made there either. Not ok(): no Landlock here.
static Fd fence(int folder) {
    const long abi = syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
    if (abi < 1) return Fd();
    const __u64 inside = LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE |
                         LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_SYM |
                         (abi >= 2 ? LANDLOCK_ACCESS_FS_REFER : 0) | (abi >= 3 ? LANDLOCK_ACCESS_FS_TRUNCATE : 0);
    landlock_ruleset_attr rules{};
    rules.handled_access_fs = inside | LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_BLOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_SOCK;
    if (abi >= 4) rules.handled_access_net = LANDLOCK_ACCESS_NET_BIND_TCP | LANDLOCK_ACCESS_NET_CONNECT_TCP;
    Fd set(int(syscall(SYS_landlock_create_ruleset, &rules, sizeof rules, 0)));
    if (!set.ok()) return Fd();
    const auto allow = [&](int fd, __u64 what) {
        landlock_path_beneath_attr a{};
        a.allowed_access = what;
        a.parent_fd = fd;
        return syscall(SYS_landlock_add_rule, int(set), LANDLOCK_RULE_PATH_BENEATH, &a, 0) == 0;
    };
    const Fd null(open("/dev/null", O_PATH | O_CLOEXEC));
    if (null.ok()) allow(null, LANDLOCK_ACCESS_FS_WRITE_FILE);
    if (folder >= 0 && !allow(folder, inside)) return Fd();
    return set;
}

int runHelper(const Helper& helper, const std::function<bool()>& halted, const std::function<void(QByteArrayView, bool)>& said) {
    // Made before fork(): afterwards the child may only make system calls.
    std::vector<char*> argv{const_cast<char*>(helper.program.constData())}, envp;
    for (const QByteArray& a : helper.args) argv.push_back(const_cast<char*>(a.constData()));
    argv.push_back(nullptr);
    static char locale[] = "LC_ALL=C.UTF-8";  // names stay as they are, messages are English
    for (char** e = environ; *e; ++e)
        if (!QByteArrayView(*e).startsWith("LC_") && !QByteArrayView(*e).startsWith("LANG")) envp.push_back(*e);
    envp.push_back(locale);
    envp.push_back(nullptr);

    int in[2], out[2], err[2];
    // A socket, because writing to a pipe nobody reads would end this process.
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, in) != 0) return kNotStarted;
    Fd inOurs(in[0]), inTheirs(in[1]);
    if (pipe2(out, O_CLOEXEC) != 0) return kNotStarted;
    Fd outOurs(out[0]), outTheirs(out[1]);
    if (pipe2(err, O_CLOEXEC) != 0) return kNotStarted;
    Fd errOurs(err[0]), errTheirs(err[1]);
    const Fd rules = fence(helper.folder);
    const int ruleSet = rules;

    const pid_t pid = fork();
    if (pid < 0) return kNotStarted;
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        setpgid(0, 0);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        signal(SIGPIPE, SIG_DFL);
        if (dup2(in[1], 0) < 0 || dup2(out[1], 1) < 0 || dup2(err[1], 2) < 0) _exit(127);
        if (helper.folder >= 0 ? fchdir(helper.folder) != 0 : chdir("/") != 0) _exit(127);
        prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
        if (ruleSet >= 0 && syscall(SYS_landlock_restrict_self, ruleSet, 0) != 0) _exit(127);
        syscall(SYS_close_range, 3U, ~0U, 4U /* CLOSE_RANGE_CLOEXEC */);
        execve(argv[0], argv.data(), envp.data());
        _exit(127);
    }
    inTheirs.close();
    outTheirs.close();
    errTheirs.close();
    if (!helper.input.isEmpty()) send(inOurs, helper.input.constData(), size_t(helper.input.size()), MSG_NOSIGNAL);
    shutdown(inOurs, SHUT_WR);  // it must never wait for more

    pollfd fds[] = {{outOurs, POLLIN, 0}, {errOurs, POLLIN, 0}};
    bool killed = false;
    char buffer[16384];
    while (fds[0].fd >= 0 || fds[1].fd >= 0) {
        if (!killed && halted()) {
            kill(-pid, SIGKILL);
            kill(pid, SIGKILL);  // if it has no group of its own yet
            killed = true;
        }
        if (poll(fds, 2, 50) < 0 && errno != EINTR) break;
        for (pollfd& f : fds) {
            if (f.fd < 0 || !f.revents) continue;
            const ssize_t n = read(f.fd, buffer, sizeof buffer);
            if (n > 0) said({buffer, n}, &f == &fds[1]);
            else if (n == 0 || errno != EINTR) f.fd = -1;
            f.revents = 0;
        }
    }
    int status = 0;
    for (;;) {
        const pid_t r = waitpid(pid, &status, killed ? 0 : WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) return killed ? kHalted : kCrashed;
        if (r == 0) {
            if (halted()) kill(-pid, SIGKILL), killed = true;
            else usleep(2000);
        }
    }
    if (killed) return kHalted;
    if (!WIFEXITED(status)) return kCrashed;
    return WEXITSTATUS(status) == 127 ? kNotStarted : WEXITSTATUS(status);
}

}  // namespace core
