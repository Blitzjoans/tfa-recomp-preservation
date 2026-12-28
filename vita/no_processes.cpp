// A program on the Vita starts no other: the C library declares these and has none of them. Each says so, as a system
// would that could not start one - what asks (the HD movies' ffmpeg, ImGui's "open in the browser") then goes without.
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C"
{
    int posix_spawn_file_actions_init(posix_spawn_file_actions_t *) { return ENOSYS; }
    int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *) { return 0; }
    int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *, int, int) { return ENOSYS; }
    int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *, int) { return ENOSYS; }
    int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *__restrict, int, const char *__restrict, int, mode_t) { return ENOSYS; }
    int posix_spawn(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *, char *const[], char *const[]) { return ENOSYS; }
    int posix_spawnp(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *, char *const[], char *const[]) { return ENOSYS; }
    pid_t waitpid(pid_t, int *, int)
    {
        errno = ECHILD;
        return -1;
    }
    int execvp(const char *, char *const[])
    {
        errno = ENOSYS;
        return -1;
    }
}