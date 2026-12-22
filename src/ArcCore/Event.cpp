#include <Arc/Runtime/Event.h>

#include <utility>

namespace Arc::Runtime
{
void EventQueue::push(Event event)
{
    events_.push_back(std::move(event));
}

bool EventQueue::poll(Event& event)
{
    if (events_.empty())
        return false;
    event = std::move(events_.front());
    events_.pop_front();
    return true;
}

void EventQueue::clear() noexcept
{
    events_.clear();
}
}
