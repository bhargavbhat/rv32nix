#pragma once

typedef int (*applet_fn)(int argc);

int applet_ls(int argc);
int applet_pwd(int argc);
int applet_cd(int argc);
int applet_echo(int argc);
int applet_cat(int argc);
int applet_cp(int argc);
int applet_wc(int argc);
int applet_head(int argc);
int applet_tail(int argc);
int applet_stat(int argc);
int applet_ps(int argc);
int applet_kill(int argc);
int applet_rm(int argc);
int applet_mv(int argc);
int applet_touch(int argc);
int applet_clear(int argc);
int applet_od(int argc);
int applet_dd(int argc);
int applet_grep(int argc);
int applet_exit(int argc);
