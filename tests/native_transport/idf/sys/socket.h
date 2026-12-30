#pragma once
using socklen_t=unsigned;
constexpr int IPPROTO_TCP=6;
extern "C" {
int setsockopt(int,int,int,const void*,socklen_t);
int getsockopt(int,int,int,void*,socklen_t*);
}
