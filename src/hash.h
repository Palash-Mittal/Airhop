#ifndef AIRHOP_HASH_H
#define AIRHOP_HASH_H

/*
 * hash.h - SHA256 of the shared file, computed by the standard
 * `sha256sum` tool (coreutils) in a child process.
 *
 *   parent                         child
 *   ------                         -----
 *   pipe(p)
 *   fork()  ---------------------> dup2(file_fd, 0)   stdin  = the file
 *                                  dup2(p[1], 1)      stdout = the pipe
 *                                  execlp("sha256sum")
 *   read(p[0])  <---- "hash  -" --
 *   waitpid()   <---- exit status -
 *
 * No crypto library is linked into AIR-HOP.
 */

#define SHA256_HEX_LENGTH 64

/* Hash everything readable from fd. 0 = ok (out holds 64 hex chars). */
int compute_sha256_fd(int fd, char out[SHA256_HEX_LENGTH + 1]);

#endif
