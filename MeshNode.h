#ifndef MESHNODE_H
#define MESHNODE_H

#include <omnetpp.h>
#include <map>
#include <queue>
#include <vector>
#include <functional>
#include <string>
#include <limits>
#include <algorithm>

using namespace omnetpp;

// ── Message kinds ─────────────────────────────────────────────────────────────
#define KIND_HELLO 1
#define KIND_DATA  2

// ── HelloMsg ──────────────────────────────────────────────────────────────────
class HelloMsg : public cMessage {
public:
    int    senderId    = -1;
    double snrToSender = 0.0;
    double queueLoad   = 0.0;
    HelloMsg() : cMessage("HelloMsg", KIND_HELLO) {}
};

// ── DataPacket ────────────────────────────────────────────────────────────────
class DataPacket : public cPacket {
public:
    int         srcId        = -1;
    int         dstId        = -1;
    int         seqNo        = 0;
    double      createdAt    = 0.0;
    int         hopCount     = 0;
    std::string strategyUsed;
    std::string subAlgoUsed;
    std::string hopPath;               // full node path e.g. "0->5->10->13"
    double      worstLinkSnr = 999.0;  // noisiest link SNR seen along path (dB)
    double      worstLinkBer = 0.0;    // worst BER seen along path
    DataPacket() : cPacket("DataPacket", KIND_DATA) {}
};

// ── QueueDrainMsg ─────────────────────────────────────────────────────────────
class QueueDrainMsg : public cMessage {
public:
    int gateIndex = -1;
    QueueDrainMsg() : cMessage("QueueDrainMsg") {}
};

// ── LinkState ─────────────────────────────────────────────────────────────────
struct LinkState {
    int    neighbourId   = -1;
    int    gateIndex     = -1;
    double distance      = 0.0;
    double baseSnr       = 0.0;
    double snr           = 0.0;
    double ber           = 0.0;
    double propagDelayMs = 0.0;
    double queueLoad     = 0.0;
};

// ── MeshNode ──────────────────────────────────────────────────────────────────
class MeshNode : public cSimpleModule {
public:
    double posX = 0.0;
    double posY = 0.0;

    // Getters called by NetworkMonitor
    long   getPktsGenerated()       const { return pktsGenerated; }
    long   getPktsReceivedAsDst()   const { return pktsReceivedAsDst; }
    long   getBytesDeliveredTotal() const { return bytesDelivered; }
    double getSumDelay()            const { return sumDelay; }

    double getAvgNeighbourSnr() const {
        if (neighbours.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& kv : neighbours) sum += kv.second.snr;
        return sum / neighbours.size();
    }

    double getAvgNeighbourBer() const {
        if (neighbours.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& kv : neighbours) sum += kv.second.ber;
        return sum / neighbours.size();
    }

    double getAvgNeighbourTraffic() const {
        if (neighbours.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& kv : neighbours) sum += kv.second.queueLoad;
        return sum / neighbours.size();
    }

    // FIX 1 (Global sub-algorithm): NetworkMonitor calls this on every node
    // once it has decided the network-wide Hybrid sub-algorithm. Nodes no
    // longer pick the sub-algorithm independently from their own local view.
    void setGlobalSubAlgorithm(const std::string& subKey) { globalSubAlgo = subKey; }
    std::string getGlobalSubAlgorithm() const { return globalSubAlgo; }

protected:
    // Parameters
    int         nodeId        = 0;
    double      txPower       = 0.0;
    double      noiseFigure   = 0.0;
    double      snrGood       = 0.0;
    double      snrPoor       = 0.0;
    double      queueCapacity = 100.0;  // double — matches NED parameter type
    std::string strategyParam;

    double wSnr     = 0.0;
    double wErr     = 0.0;
    double wTraffic = 0.0;

    double areaSize             = 0.0;
    double positionJitterFactor = 0.0;
    double fadingStdDev         = 0.0;
    double linkRateBps          = 0.0;
    double trafficMeanInterval  = 0.0;
    bool   allNodesGenerate     = false;

    double burstProbability   = 0.0;
    double burstMultiplier    = 1.0;
    double burstCheckInterval = 0.0;
    double burstDuration      = 0.0;
    double simStopTime        = 0.0;

    // FIX 2 param: minimum gap between reactive immediate rebuilds, so a burst
    // of poor-SNR packets can't storm rebuildRoutes() every single message.
    double minRebuildGap = 0.3;
    simtime_t lastRebuildTime = 0;

    // FIX 1: sub-algorithm key decided externally by NetworkMonitor and
    // broadcast to every node. Only consulted when strategyParam == "hybrid".
    std::string globalSubAlgo = "loadbalance";

    // State
    std::map<int, LinkState>  neighbours;
    std::map<int, int>        routingTable;
    std::map<int, int>        gateQueueLen;
    std::queue<cPacket*>      txQueue;

    std::string previousActiveAlgo;
    std::string lastActiveAlgo;

    int    seqCounter        = 0;
    long   pktsGenerated     = 0;
    long   pktsReceivedAsDst = 0;
    double sumDelay          = 0.0;
    long   bytesDelivered    = 0;

    double lastAvgSnr     = 0.0;
    double lastAvgTraffic = 0.0;
    double lastAvgBer     = 0.0;

    bool inBurst       = false;
    bool stoppedLogged = false;

    // Timers
    cMessage* helloTimer    = nullptr;
    cMessage* routeTimer    = nullptr;
    cMessage* generateTimer = nullptr;
    cMessage* burstTimer    = nullptr;
    cMessage* burstEndTimer = nullptr;

    // Signals
    simsignal_t sig_e2eDelay;
    simsignal_t sig_hopCount;
    simsignal_t sig_queueLen;
    simsignal_t sig_snrLink;
    simsignal_t sig_ber;
    simsignal_t sig_strategySwitch;
    simsignal_t sig_pktReceived;
    simsignal_t sig_pktDropped;

    // ── HopDecision: full candidate breakdown for path-selection logging ───────
    struct HopDecision {
        int    gateIndex   = -1;
        int    chosenNbr   = -1;
        double chosenScore = 0.0;
        double chosenSnr   = 0.0;   // SNR of the chosen link (dB)
        double chosenBer   = 0.0;   // BER of the chosen link

        // FIX 3: true only if every neighbour failed the SNR floor and we
        // had to fall back to the least-bad one to avoid total route loss.
        bool usedFloorFallback = false;

        struct Candidate {
            int    nbrId;
            double distToDst;
            double linkCost;
            double snr;
            double ber;
            double score;
            bool   rejectedByFloor = false;
        };
        std::vector<Candidate> candidates;
    };

    // Lifecycle
    virtual void initialize()             override;
    virtual void handleMessage(cMessage*) override;
    virtual void finish()                 override;

    bool stillActive() const { return simTime().dbl() < simStopTime; }

    static void computeGridPosition(int id, int numNodes, double areaSizeP,
                                     double jitterFactor, double& outX, double& outY);

    double computeSnr(double distanceM) const;
    double snrToBer(double snrDb)       const;

    // Cost functions
    double linkCost_shortest   (const LinkState& ls) const;
    double linkCost_loadbalance(const LinkState& ls) const;
    double linkCost_qot        (const LinkState& ls) const;
    double linkCost_hybrid     (const LinkState& ls) const;

    // Classification helpers
    std::string classifySnr    (double snr)  const;
    std::string classifyTraffic(double load) const;
    std::string classifyError  (double ber)  const;
    std::string algoDisplayName(const std::string& key) const;

    // Routing
    HopDecision greedyNextHop(int dstId,
                    std::function<double(const LinkState&)> costFn);

    void rebuildRoutes();
    void forwardPacket(DataPacket* pkt);
    void sendHello();
    void generatePacket();

    // FIX 2: reactive rebuild triggered when a received packet shows a
    // worstLinkSNR below snrPoor, instead of waiting for the 2s routeTimer.
    void triggerImmediateRebuild(const char* reason);
};

#endif // MESHNODE_H
