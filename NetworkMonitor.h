#pragma once
#include <omnetpp.h>
#include <deque>
#include <string>
#include "MeshNode.h"

using namespace omnetpp;

class NetworkMonitor : public cSimpleModule
{
  protected:
    double    reportInterval;
    int       numNodes;
    cMessage* reportTimer = nullptr;

    long      lastBytesDelivered = 0;
    simtime_t lastReportTime;

    // ── FIX 1: Global sub-algorithm ─────────────────────────────────────────
    // NetworkMonitor is the single place that decides which Hybrid
    // sub-algorithm (shortest / loadbalance / qot) is active network-wide,
    // then broadcasts it to every MeshNode. This replaces each node
    // independently deciding from its own noisy local neighbour view.
    double      algoDecisionInterval = 2.0;
    cMessage*   algoTimer = nullptr;

    std::deque<double> compositeHistory;
    static constexpr size_t kHistorySize = 20;
    std::string lastGlobalSubAlgo;

    virtual void initialize() override;
    virtual void handleMessage(cMessage* msg) override;
    virtual void finish() override;

    void printReport();
    void decideGlobalAlgorithm();
};
