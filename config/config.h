#pragma once

const static struct config{
    const int PAGESIZE;
    const int IOSIZE;
} config = {
    .PAGESIZE = 4096,
    .IOSIZE = 24*1024*1024,
};