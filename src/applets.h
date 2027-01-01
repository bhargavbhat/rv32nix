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
    UBOX_MKDIR,
    UBOX_RMDIR,
    UBOX_MOUNT,
    UBOX_UMOUNT,
    UBOX_PS,
    UBOX_KILL,
    UBOX_SLEEP,
    UBOX_DATE,
    UBOX_UPTIME,
    UBOX_TRUE,
    UBOX_FALSE,
    UBOX_TEST,
    UBOX_JOBS,
    UBOX_FG,
    UBOX_COUNT
};

int ubox_main(int cmd, int argc);
