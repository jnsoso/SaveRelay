// Runs inside Shizuku (with the shell's file access), so SaveRelay can reach saves that
// other emulators keep in their Android/data folders, which Android 13+ hides from apps.
package app.saverelay;

interface IFileService {
    // Shizuku calls this to stop the service. The number is fixed by Shizuku.
    void destroy() = 16777114;

    // One line per entry: d|<modified ms>|<size>|<name> or f|...
    String list(String path) = 1;
    byte[] read(String path) = 2;
    boolean write(String path, in byte[] data) = 3;
    boolean remove(String path) = 4;
}
