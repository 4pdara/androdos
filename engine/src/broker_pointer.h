#pragma once
#include <memory>

// Owns one of a run's brokers (the engine's side of a file dialog, the webcam,
// the microphone...). Each has threads of its own that Windows can hold, such as
// a camera driver that does not answer. finish() waits seconds for them; a
// broker whose thread did not end by then stays, with what the thread uses,
// until this process ends. Destroying it would end the engine
// (std::thread's destructor) with the app's result not yet written.
template <typename Broker>
struct FinishBroker {
    void operator()(Broker* broker) const {
        broker->finish();
        if (broker->stopped()) delete broker;
    }
};

template <typename Broker>
using BrokerPointer = std::unique_ptr<Broker, FinishBroker<Broker>>;
