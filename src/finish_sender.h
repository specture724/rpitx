#pragma once

// 最后一批样本可能在 stop() 时才提交给 DMA。
template<class Sender>
int finish_sender(Sender *sender)
{
    bool valid = sender->ok();
    int status = sender->stop();
    delete sender;
    return !valid || status != 0;
}
