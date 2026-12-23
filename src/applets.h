#pragma once

typedef int (*applet_fn)(int argc);

int applet_ls(int argc);
int applet_cat(int argc);
int applet_cp(int argc);
int applet_rm(int argc);
int applet_mv(int argc);
int applet_mkdir(int argc);
int applet_rmdir(int argc);
int applet_mount(int argc);
int applet_umount(int argc);
int applet_ps(int argc);
int applet_kill(int argc);
