#pragma once

enum
{
    UBOX_ECHO = 0,
    UBOX_CD,
    UBOX_PWD,
    UBOX_LS,
    UBOX_CAT,
    UBOX_CP,
    UBOX_RM,
    UBOX_MV,
    UBOX_RENAME,
    UBOX_MKDIR,
    UBOX_RMDIR,
    UBOX_MOUNT,
    UBOX_UMOUNT,
    UBOX_PS,
    UBOX_KILL,
    UBOX_COUNT
};

int ubox_main(int cmd, int argc);
