#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <thread>

// Данные события: передаются по указателю, не копируются.
struct Event {
    int id;
};

std::mutex mtx;
std::condition_variable cond;
bool ready = false;
Event* event = nullptr;

// Поставщик: раз в секунду инициирует событие.
void provide(Event* ev) {
    std::unique_lock<std::mutex> lock(mtx);
    if (ready)               // предыдущее событие ещё не обработано
        return;
    event = ev;
    ready = true;
    std::cout << "provided " << event->id << std::endl;
    cond.notify_one();
}

// Потребитель: ждёт событие без расхода процессорного времени.
void consume() {
    std::unique_lock<std::mutex> lock(mtx);
    while (!ready)           // защита от ложных пробуждений
        cond.wait(lock);
    Event* ev = event;
    event = nullptr;
    ready = false;
    std::cout << "consumed " << ev->id << std::endl;
    delete ev;
}

int main() {
    std::thread consumer([] {
        while (true)
            consume();
        });

    std::thread provider([] {
        for (int i = 1; ; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            provide(new Event{ i });
        }
        });

    provider.join();
    consumer.join();
    return 0;
}