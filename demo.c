#include "tinyFS.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void report_error(const char *operation)
{
    fprintf(stderr, "TinyFS demo: %s failed\n", operation);
}

int main(int argc, char **argv)
{
    char *diskName = argc > 1 ? argv[1] : "tinyFSDemoDisk";
    const char *password = "tinyfs-demo-password";
    char payload[300];
    char readback[sizeof(payload)] = {0};
    int mounted = 0;
    int discardFD = -1;
    int fileFD = -1;
    int result = EXIT_FAILURE;

    for (int i = 0; i < (int)sizeof(payload); i++)
        payload[i] = (char)('a' + i % 26);

    printf("Formatting %s with a demo password...\n", diskName);
    if (tfs_mkfs(diskName, DEFAULT_DISK_SIZE, password) < 0) {
        report_error("format");
        goto cleanup;
    }
    puts("Trying to mount with an incorrect password...");
    if (tfs_mount(diskName, "incorrect-password") >= 0) {
        mounted = 1;
        report_error("incorrect password was accepted");
        goto cleanup;
    }
    puts("Incorrect password rejected as expected.");

    puts("Trying to mount with the correct password...");
    if (tfs_mount(diskName, password) < 0) {
        report_error("mount");
        goto cleanup;
    }
    mounted = 1;
    puts("Correct password accepted; filesystem mounted.");

    discardFD = tfs_openFile("discard");
    fileFD = tfs_openFile("report");
    if (discardFD < 0 || fileFD < 0) {
        report_error("open");
        goto cleanup;
    }
    if (tfs_writeFile(fileFD, payload, sizeof(payload)) < 0) {
        report_error("write");
        goto cleanup;
    }
    if (tfs_deleteFile(discardFD) < 0) {
        report_error("delete temporary file");
        goto cleanup;
    }
    discardFD = -1;

    puts("\nFile blocks before defragmenting:");
    if (tfs_displayFragments() < 0 || tfs_defrag() < 0) {
        report_error("defragment");
        goto cleanup;
    }
    puts("File blocks after defragmenting:");
    if (tfs_displayFragments() < 0) {
        report_error("display fragments");
        goto cleanup;
    }

    if (tfs_seek(fileFD, BLOCKSIZE - 4) < 0 ||
        tfs_readByte(fileFD, &readback[BLOCKSIZE - 4]) < 0 ||
        readback[BLOCKSIZE - 4] != payload[BLOCKSIZE - 4]) {
        report_error("seek across data blocks");
        goto cleanup;
    }
    if (tfs_seek(fileFD, 0) < 0) {
        report_error("seek");
        goto cleanup;
    }
    for (int i = 0; i < (int)sizeof(payload); i++) {
        if (tfs_readByte(fileFD, &readback[i]) < 0) {
            report_error("read");
            goto cleanup;
        }
    }
    if (memcmp(payload, readback, sizeof(payload)) != 0) {
        report_error("verify read data");
        goto cleanup;
    }
    puts("\n300 bytes VERIFIED read succesfully after defrag");

    if (tfs_rename(fileFD, "summary") < 0) {
        report_error("rename");
        goto cleanup;
    }
    puts("\nDirectory after rename:");
    if (tfs_readdir() < 0) {
        report_error("list directory");
        goto cleanup;
    }

    if (tfs_closeFile(fileFD) < 0) {
        report_error("close");
        goto cleanup;
    }
    fileFD = -1;
    fileFD = tfs_openFile("summary");
    if (fileFD < 0) {
        report_error("reopen renamed file");
        goto cleanup;
    }
    if (tfs_deleteFile(fileFD) < 0) {
        report_error("delete renamed file");
        goto cleanup;
    }
    fileFD = -1;

    puts("\nDirectory after deleting the file (should be empty):");
    if (tfs_readdir() < 0) {
        report_error("list directory");
        goto cleanup;
    }
    if (tfs_unmount() < 0) {
        report_error("unmount");
        goto cleanup;
    }
    mounted = 0;
    result = EXIT_SUCCESS;

cleanup:
    if (fileFD >= 0)
        tfs_closeFile(fileFD);
    if (discardFD >= 0)
        tfs_closeFile(discardFD);
    if (mounted)
        tfs_unmount();
    return result;
}
