#include <cmath>
#include <vector>
#include <algorithm>
#include "NetworkMonitor.h"

Define_Module(NetworkMonitor);

void NetworkMonitor::initialize()
{
    reportInterval        = par("reportInterval");
    numNodes              = par("numNodes");
    algoDecisionInterval  = par("algoDecisionInterval");

    reportTimer = new cMessage("reportTimer");
    scheduleAt(simTime() + reportInterval, reportTimer);
    lastReportTime = simTime();

    algoTimer = new cMessage("algoTimer");
    scheduleAt(simTime() + algoDecisionInterval, algoTimer);

    // Make an initial decision right away so nodes aren't stuck on the
    // hardcoded default ("loadbalance") for the first interval.
    decideGlobalAlgorithm();
}

void NetworkMonitor::handleMessage(cMessage* msg)
{
    if (msg == reportTimer) {
        printReport();
        scheduleAt(simTime() + reportInterval, reportTimer);
        return;
    }
    if (msg == algoTimer) {
        decideGlobalAlgorithm();
        scheduleAt(simTime() + algoDecisionInterval, algoTimer);
        return;
    }
    delete msg;
}

// ---------------------------------------------------------------------------
// decideGlobalAlgorithm — FIX 1
//
// Aggregates network-wide average SNR / BER / traffic across every node,
// computes one composite score, keeps a short rolling history of it to
// derive adaptive tertile cuts (same idea as the old per-node logic, but
// now done exactly once, centrally), and pushes the resulting sub-algorithm
// choice out to every node via setGlobalSubAlgorithm().
// ---------------------------------------------------------------------------

void NetworkMonitor::decideGlobalAlgorithm()
{
    cModule* parent = getParentModule();

    double sumSnr = 0.0, sumBer = 0.0, sumTraffic = 0.0;
    int n = 0;
    std::vector<MeshNode*> nodes;

    for (int i = 0; i < numNodes; i++) {
        cModule* sub = parent->getSubmodule("node", i);
        if (!sub) continue;
        MeshNode* node = check_and_cast<MeshNode*>(sub);
        nodes.push_back(node);

        sumSnr     += node->getAvgNeighbourSnr();
        sumBer     += node->getAvgNeighbourBer();
        sumTraffic += node->getAvgNeighbourTraffic();
        n++;
    }
    if (n == 0) return;

    double avgSnr     = sumSnr / n;
    double avgBer     = sumBer / n;
    double avgTraffic = sumTraffic / n;

    double berDb          = -10.0 * std::log10(std::max(avgBer, 1e-12));
    double berScore       = std::max(0.0, std::min(20.0, berDb));
    double trafficPenalty = std::max(0.0, std::min(1.0, avgTraffic)) * 20.0;
    double composite      = avgSnr + berScore - trafficPenalty;

    compositeHistory.push_back(composite);
    if (compositeHistory.size() > kHistorySize) compositeHistory.pop_front();

    std::vector<double> sorted(compositeHistory.begin(), compositeHistory.end());
    std::sort(sorted.begin(), sorted.end());
    size_t hn      = sorted.size();
    double lowCut  = sorted[std::max((size_t)0, (size_t)((hn - 1) / 3))];
    double highCut = sorted[std::max((size_t)0, (size_t)((2 * (hn - 1)) / 3))];

    std::string subKey;
    if      (composite <= lowCut)  subKey = "qot";
    else if (composite >= highCut) subKey = "shortest";
    else                            subKey = "loadbalance";

    if (subKey != lastGlobalSubAlgo) {
        EV_INFO << "[NetworkMonitor] GLOBAL ALGORITHM SWITCH: "
                << (lastGlobalSubAlgo.empty() ? std::string("(initial)") : lastGlobalSubAlgo)
                << " -> " << subKey
                << " | networkAvgSNR=" << avgSnr << "dB"
                << " networkAvgBER="   << avgBer
                << " networkAvgTraffic=" << avgTraffic
                << " composite="       << composite
                << " tertile cuts=["   << lowCut << ", " << highCut << "]\n";
        lastGlobalSubAlgo = subKey;
    }

    for (MeshNode* node : nodes) node->setGlobalSubAlgorithm(subKey);
}

void NetworkMonitor::printReport()
{
    cModule* parent = getParentModule();

    long   totalGenerated       = 0;
    long   totalReceived        = 0;
    long   totalBytesDelivered  = 0;
    double totalDelaySum        = 0.0;
    double totalSnr             = 0.0;
    int    snrSamples           = 0;

    for (int i = 0; i < numNodes; i++) {
        cModule* sub = parent->getSubmodule("node", i);
        if (!sub) continue;
        MeshNode* node = check_and_cast<MeshNode*>(sub);

        totalGenerated      += node->getPktsGenerated();
        totalReceived       += node->getPktsReceivedAsDst();
        totalBytesDelivered += node->getBytesDeliveredTotal();
        totalDelaySum       += node->getSumDelay();
        totalSnr            += node->getAvgNeighbourSnr();
        snrSamples++;
    }

    // --- Derived metrics ---

    // Average SNR across all nodes
    double avgSnr = (snrSamples > 0) ? totalSnr / snrSamples : 0.0;

    // End-to-end delay: mean across all successfully delivered packets (ms)
    double avgDelayMs = (totalReceived > 0)
                        ? (totalDelaySum / totalReceived) * 1000.0
                        : 0.0;

    // Packet Delivery Ratio: fraction of generated packets successfully received
    double pdr = (totalGenerated > 0)
                 ? (double)totalReceived / totalGenerated * 100.0
                 : 0.0;

    // Throughput: bytes delivered in this interval converted to kbps
    long   bytesSinceLast = totalBytesDelivered - lastBytesDelivered;
    double elapsed        = (simTime() - lastReportTime).dbl();
    double throughputBps  = (elapsed > 0) ? (bytesSinceLast * 8.0) / elapsed : 0.0;
    double throughputKbps = throughputBps / 1000.0;

    // Cumulative throughput since simulation start (for reference)
    double totalElapsed         = simTime().dbl();
    double cumulativeThroughput = (totalElapsed > 0)
                                  ? (totalBytesDelivered * 8.0) / totalElapsed / 1000.0
                                  : 0.0;

    // Packets dropped = generated but never received
    long totalDropped = totalGenerated - totalReceived;

    EV_INFO << "\n========== NETWORK PERFORMANCE REPORT @ t=" << simTime() << "s ==========\n"
            << "\n"
            << "  [Routing]\n"
            << "    Active global sub-algorithm : " << (lastGlobalSubAlgo.empty() ? "(none yet)" : lastGlobalSubAlgo) << "\n"
            << "\n"
            << "  [Signal Quality]\n"
            << "    Network-wide avg SNR        : " << avgSnr << " dB\n"
            << "\n"
            << "  [Throughput]\n"
            << "    Interval throughput         : " << throughputKbps    << " kbps"
            << "  (last " << elapsed << "s, " << bytesSinceLast << " bytes)\n"
            << "    Cumulative avg throughput   : " << cumulativeThroughput << " kbps"
            << "  (since t=0)\n"
            << "\n"
            << "  [Latency]\n"
            << "    Avg end-to-end delay        : " << avgDelayMs << " ms\n"
            << "\n"
            << "  [Reliability]\n"
            << "    Packet Delivery Ratio (PDR) : " << pdr << " %"
            << "  (" << totalReceived << " received / " << totalGenerated << " generated)\n"
            << "    Packets dropped             : " << totalDropped << "\n"
            << "\n"
            << "=================================================================\n\n";

    // Update state for next interval
    lastBytesDelivered = totalBytesDelivered;
    lastReportTime     = simTime();
}

void NetworkMonitor::finish()
{
    printReport();
    EV_INFO << "[NetworkMonitor] Final report generated at simulation end.\n";
    if (reportTimer) cancelAndDelete(reportTimer);
    if (algoTimer)   cancelAndDelete(algoTimer);
}
