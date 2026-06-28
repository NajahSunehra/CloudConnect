#define _USE_MATH_DEFINES
#include <cmath>
#include "MeshNode.h"

Define_Module(MeshNode);

static int getNumNodes(cModule* parent) {
    return parent->getSubmoduleVectorSize("node");
}

static MeshNode* getNodeAt(cModule* parent, int id) {
    cModule* sub = parent->getSubmodule("node", id);
    return sub ? check_and_cast<MeshNode*>(sub) : nullptr;
}

// ---------------------------------------------------------------------------
// computeGridPosition
// ---------------------------------------------------------------------------

void MeshNode::computeGridPosition(int id, int numNodes, double areaSizeP,
                                    double jitterFactor, double& outX, double& outY)
{
    int cols = (int)std::ceil(std::sqrt((double)numNodes));
    double spacing = areaSizeP / (cols + 1);
    double baseX = spacing * (id % cols + 1);
    double baseY = spacing * (id / cols + 1);

    double jitterX = spacing * jitterFactor * std::sin(id * 12.9898 + 3.1);
    double jitterY = spacing * jitterFactor * std::cos(id * 78.233 + 1.7);

    outX = baseX + jitterX;
    outY = baseY + jitterY;
}

// ---------------------------------------------------------------------------
// initialize
// ---------------------------------------------------------------------------

void MeshNode::initialize()
{
    nodeId        = par("nodeId");
    txPower       = par("txPower");
    noiseFigure   = par("noiseFigure");
    snrGood       = par("snrThresholdGood");
    snrPoor       = par("snrThresholdPoor");
    queueCapacity = par("queueCapacity");
    strategyParam = par("routingStrategy").stdstringValue();

    wSnr     = par("wSnr");
    wErr     = par("wErr");
    wTraffic = par("wTraffic");

    areaSize             = par("areaSize");
    positionJitterFactor = par("positionJitterFactor");

    fadingStdDev        = par("fadingStdDev");
    linkRateBps         = par("linkRateBps");
    trafficMeanInterval = par("trafficMeanInterval");
    allNodesGenerate    = par("allNodesGenerate");

    burstProbability   = par("burstProbability");
    burstMultiplier    = par("burstMultiplier");
    burstCheckInterval = par("burstCheckInterval");
    burstDuration      = par("burstDuration");

    simStopTime   = par("simStopTime");
    minRebuildGap = par("minRebuildGap");

    int numNodes = getNumNodes(getParentModule());
    computeGridPosition(nodeId, numNodes, areaSize, positionJitterFactor, posX, posY);

    sig_e2eDelay       = registerSignal("e2eDelay");
    sig_hopCount       = registerSignal("hopCount");
    sig_queueLen       = registerSignal("queueLen");
    sig_snrLink        = registerSignal("snrLink");
    sig_ber            = registerSignal("ber");
    sig_strategySwitch = registerSignal("strategySwitch");
    sig_pktReceived    = registerSignal("pktReceived");
    sig_pktDropped     = registerSignal("pktDropped");

    for (int g = 0; g < gateSize("port$o"); g++) {
        cGate* out = gate("port$o", g);
        if (!out->isConnected()) continue;
        cModule* peer = out->getNextGate()->getOwnerModule();
        MeshNode* peerNode = check_and_cast<MeshNode*>(peer);
        int peerId = peerNode->par("nodeId");

        double peerX, peerY;
        computeGridPosition(peerId, numNodes, areaSize, positionJitterFactor, peerX, peerY);

        double dx   = posX - peerX;
        double dy   = posY - peerY;
        double dist = std::sqrt(dx*dx + dy*dy);

        LinkState ls;
        ls.neighbourId   = peerId;
        ls.gateIndex     = g;
        ls.distance      = dist;
        ls.baseSnr       = computeSnr(dist);
        ls.snr           = ls.baseSnr;
        ls.ber           = snrToBer(ls.snr);
        ls.propagDelayMs = (dist / 3e8) * 1000.0;
        ls.queueLoad     = 0.0;
        neighbours[peerId] = ls;
    }

    rebuildRoutes();

    helloTimer    = new cMessage("helloTimer");
    routeTimer    = new cMessage("routeTimer");
    generateTimer = new cMessage("generateTimer");
    burstTimer    = new cMessage("burstTimer");

    scheduleAt(simTime() + uniform(0, 0.5),       helloTimer);
    scheduleAt(simTime() + uniform(0.1, 0.6),     routeTimer);
    if (allNodesGenerate || nodeId % 2 == 0)
        scheduleAt(simTime() + uniform(0.1, 1.0), generateTimer);
    scheduleAt(simTime() + uniform(1.0, burstCheckInterval), burstTimer);
}

// ---------------------------------------------------------------------------
// handleMessage
// ---------------------------------------------------------------------------

void MeshNode::handleMessage(cMessage* msg)
{
    if (msg->isSelfMessage()) {
        if (msg == helloTimer) {
            if (stillActive()) {
                sendHello();
                scheduleAt(simTime() + 0.5 + uniform(-0.05, 0.05), helloTimer);
            } else if (!stoppedLogged) {
                EV_INFO << "[Node " << nodeId << "] Communication window ended\n";
                stoppedLogged = true;
            }
        }
        else if (msg == routeTimer) {
            if (stillActive()) {
                rebuildRoutes();
                scheduleAt(simTime() + 2.0, routeTimer);
            }
        }
        else if (msg == generateTimer) {
            if (stillActive()) {
                generatePacket();
                double interval = inBurst
                    ? (trafficMeanInterval / burstMultiplier)
                    : trafficMeanInterval;
                scheduleAt(simTime() + exponential(interval), generateTimer);
            }
        }
        else if (msg == burstTimer) {
            if (stillActive()) {
                if (!inBurst && uniform(0, 1) < burstProbability) {
                    inBurst = true;
                    EV_INFO << "[Node " << nodeId << "] TRAFFIC BURST START rate x"
                            << burstMultiplier << " for " << burstDuration << "s\n";
                    burstEndTimer = new cMessage("burstEndTimer");
                    scheduleAt(simTime() + burstDuration, burstEndTimer);
                }
                scheduleAt(simTime() + burstCheckInterval, burstTimer);
            }
        }
        else if (msg == burstEndTimer) {
            inBurst = false;
            EV_INFO << "[Node " << nodeId << "] TRAFFIC BURST END\n";
            delete burstEndTimer;
            burstEndTimer = nullptr;
        }
        else if (auto* drain = dynamic_cast<QueueDrainMsg*>(msg)) {
            int g = drain->gateIndex;
            if (gateQueueLen[g] > 0) gateQueueLen[g]--;
            for (auto& kv : neighbours) {
                if (kv.second.gateIndex == g)
                    kv.second.queueLoad = std::min(1.0,
                        (double)gateQueueLen[g] / queueCapacity);
            }
            delete drain;
        }
        return;
    }

    if (msg->getKind() == KIND_HELLO) {
        HelloMsg* hello = check_and_cast<HelloMsg*>(msg);
        int sid = hello->senderId;
        if (neighbours.count(sid)) {
            neighbours[sid].snr       = hello->snrToSender;
            neighbours[sid].ber       = snrToBer(hello->snrToSender);
            neighbours[sid].queueLoad = hello->queueLoad;
            emit(sig_snrLink, hello->snrToSender);
            emit(sig_ber,     neighbours[sid].ber);
        }
        delete msg;
        return;
    }

    if (msg->getKind() == KIND_DATA) {
        DataPacket* pkt = check_and_cast<DataPacket*>(msg);
        pkt->hopCount++;

        // ── FIX 2: SNR threshold dropping ───────────────────────────────────
        // If this packet already picked up a link below snrPoor somewhere
        // upstream, don't wait for the periodic 2s routeTimer — refresh this
        // node's routes immediately so it can react to fading faster.
        if (pkt->worstLinkSnr < snrPoor) {
            triggerImmediateRebuild("worstLinkSNR breach on received packet");
        }

        if (pkt->hopCount > 32) {
            emit(sig_pktDropped, 1L);
            EV_WARN << "[Node " << nodeId << "] Dropping pkt#" << pkt->seqNo
                    << " exceeded max hop count\n";
            delete pkt;
            return;
        }

        if (pkt->dstId == nodeId) {
            double delay = (simTime() - pkt->createdAt).dbl();
            pktsReceivedAsDst++;
            sumDelay       += delay;
            bytesDelivered += pkt->getByteLength();

            emit(sig_e2eDelay,    delay);
            emit(sig_hopCount,    (long)pkt->hopCount);
            emit(sig_pktReceived, 1L);

            // Complete hop path — append final destination
            std::string fullPath = pkt->hopPath + std::to_string(nodeId);

            // Verdict: was the path noise-optimal?
            std::string snrVerdict = (pkt->worstLinkSnr >= snrGood) ? "GOOD"
                                   : (pkt->worstLinkSnr >= snrPoor) ? "MODERATE"
                                   : "POOR";

            EV_INFO << "[Node " << nodeId << "] RECEIVED pkt#" << pkt->seqNo
                    << "\n    fullPath      = " << fullPath
                    << "\n    worstLinkSNR  = " << pkt->worstLinkSnr << "dB (" << snrVerdict << ")"
                    << "\n    worstLinkBER  = " << pkt->worstLinkBer
                    << "\n    delay         = " << delay * 1000 << "ms"
                    << "\n    hopCount      = " << pkt->hopCount
                    << "\n    algorithm     = " << pkt->subAlgoUsed << "\n";
            delete pkt;
        } else {
            forwardPacket(pkt);
        }
        return;
    }

    delete msg;
}

// ---------------------------------------------------------------------------
// finish
// ---------------------------------------------------------------------------

void MeshNode::finish()
{
    while (!txQueue.empty()) {
        delete txQueue.front();
        txQueue.pop();
    }
    cancelAndDelete(helloTimer);
    cancelAndDelete(routeTimer);
    cancelAndDelete(generateTimer);
    cancelAndDelete(burstTimer);
    if (burstEndTimer) cancelAndDelete(burstEndTimer);
}

// ---------------------------------------------------------------------------
// Physical-layer helpers
// ---------------------------------------------------------------------------

double MeshNode::computeSnr(double distanceM) const
{
    if (distanceM < 1.0) distanceM = 1.0;
    double fspl_dB   = 20*std::log10(distanceM)
                     + 20*std::log10(2.4e9)
                     + 20*std::log10(4*M_PI/3e8);
    double rxPower   = txPower - fspl_dB;
    double noise_dBm = -174.0 + 10*std::log10(20e6) + noiseFigure;
    return rxPower - noise_dBm;
}

double MeshNode::snrToBer(double snrDb) const
{
    double snrLin = std::pow(10.0, snrDb / 10.0);
    double x      = std::sqrt(snrLin);
    if (x < 1e-9) return 0.5;
    double ber = 0.5 * std::exp(-x*x) / (x * std::sqrt(M_PI));
    return std::max(ber, 1e-12);
}

// ---------------------------------------------------------------------------
// Link-cost functions
// ---------------------------------------------------------------------------

double MeshNode::linkCost_shortest(const LinkState& ls) const
{
    (void)ls; return 1.0;
}

double MeshNode::linkCost_loadbalance(const LinkState& ls) const
{
    return 1.0 + 10.0 * ls.queueLoad;
}

// QoT-Aware: penalises poor SNR and high BER
double MeshNode::linkCost_qot(const LinkState& ls) const
{
    double snrNorm    = std::max(0.0, std::min(1.0, (ls.snr - 5.0) / 25.0));
    double berPenalty = -10.0 * std::log10(std::max(ls.ber, 1e-12));
    double cost = (1.0 - snrNorm) * 5.0
                + (20.0 - std::min(berPenalty, 20.0)) * 0.25;
    return std::max(cost, 0.1);
}

// Hybrid: weighted combination of SNR, BER and traffic penalties
double MeshNode::linkCost_hybrid(const LinkState& ls) const
{
    double snrRange   = std::max(snrGood - snrPoor, 1e-6);
    double snrNorm    = std::max(0.0, std::min(1.0, (ls.snr - snrPoor) / snrRange));
    double snrPenalty = 1.0 - snrNorm;

    double berDb        = -10.0 * std::log10(std::max(ls.ber, 1e-12));
    double berNorm      = std::max(0.0, std::min(1.0, berDb / 20.0));
    double errorPenalty = 1.0 - berNorm;

    double trafficPenalty = std::max(0.0, std::min(1.0, ls.queueLoad));

    double cost = wSnr * snrPenalty + wErr * errorPenalty + wTraffic * trafficPenalty;
    return std::max(cost, 0.05);
}

// ---------------------------------------------------------------------------
// Classification helpers
// ---------------------------------------------------------------------------

std::string MeshNode::classifySnr(double snr) const
{
    if (snr >= snrGood) return "GOOD";
    if (snr >= snrPoor) return "MODERATE";
    return "POOR";
}

std::string MeshNode::classifyTraffic(double load) const
{
    if (load < 0.3) return "LOW";
    if (load < 0.7) return "MEDIUM";
    return "HIGH";
}

std::string MeshNode::classifyError(double ber) const
{
    if (ber < 1e-5) return "LOW";
    if (ber < 1e-3) return "MODERATE";
    return "HIGH";
}

std::string MeshNode::algoDisplayName(const std::string& key) const
{
    if (key == "shortest")    return "Shortest Path Routing";
    if (key == "loadbalance") return "Load-Balanced Routing";
    if (key == "qot")         return "QoT-Aware Routing";
    if (key == "hybrid")      return "Hybrid Adaptive Routing";
    return key;
}

// ---------------------------------------------------------------------------
// greedyNextHop — scores all neighbours, applies the SNR floor (FIX 3),
// and returns the full HopDecision for logging.
// ---------------------------------------------------------------------------

MeshNode::HopDecision MeshNode::greedyNextHop(int dstId,
    std::function<double(const LinkState&)> costFn)
{
    HopDecision result;

    // Direct neighbour — one hop away. There is no alternative route to this
    // destination, so the SNR floor cannot be applied here; we always deliver,
    // but still flag it if the link happens to be poor.
    if (neighbours.count(dstId)) {
        const LinkState& ls = neighbours.at(dstId);
        result.gateIndex   = ls.gateIndex;
        result.chosenNbr   = dstId;
        result.chosenScore = 0.0;
        result.chosenSnr   = ls.snr;
        result.chosenBer   = ls.ber;
        HopDecision::Candidate c;
        c.nbrId           = dstId;
        c.distToDst       = 0.0;
        c.linkCost        = costFn(ls);
        c.snr             = ls.snr;
        c.ber             = ls.ber;
        c.score           = 0.0;
        c.rejectedByFloor = (ls.snr < snrPoor);
        result.candidates.push_back(c);
        return result;
    }

    cModule*  parent  = getParentModule();
    MeshNode* dstNode = getNodeAt(parent, dstId);
    if (!dstNode) return result;

    double bestScore         = std::numeric_limits<double>::max();
    double bestFallbackScore = std::numeric_limits<double>::max();
    int    fallbackGate = -1, fallbackNbr = -1;
    double fallbackSnr = 0.0, fallbackBer = 0.0;

    for (auto& kv : neighbours) {
        const LinkState& ls = kv.second;
        MeshNode* nbrNode = getNodeAt(parent, ls.neighbourId);
        if (!nbrNode) continue;

        double dx        = dstNode->posX - nbrNode->posX;
        double dy        = dstNode->posY - nbrNode->posY;
        double distToDst = std::sqrt(dx*dx + dy*dy);
        double lCost     = costFn(ls);
        double score     = distToDst + lCost * 20.0;
        bool   belowFloor = ls.snr < snrPoor;

        HopDecision::Candidate c;
        c.nbrId           = ls.neighbourId;
        c.distToDst       = distToDst;
        c.linkCost        = lCost;
        c.snr             = ls.snr;
        c.ber             = ls.ber;
        c.score           = score;
        c.rejectedByFloor = belowFloor;
        result.candidates.push_back(c);

        // ── FIX 3: Path SNR floor constraint ────────────────────────────────
        // Never hop onto a link below snrPoor, even if it geometrically looks
        // cheapest. We still remember the least-bad rejected candidate as a
        // fallback in case literally every neighbour fails the floor.
        if (belowFloor) {
            if (score < bestFallbackScore) {
                bestFallbackScore = score;
                fallbackGate = ls.gateIndex;
                fallbackNbr  = ls.neighbourId;
                fallbackSnr  = ls.snr;
                fallbackBer  = ls.ber;
            }
            continue;
        }

        if (score < bestScore) {
            bestScore          = score;
            result.gateIndex   = ls.gateIndex;
            result.chosenNbr   = ls.neighbourId;
            result.chosenScore = score;
            result.chosenSnr   = ls.snr;
            result.chosenBer   = ls.ber;
        }
    }

    if (result.gateIndex < 0 && fallbackGate >= 0) {
        // Every neighbour failed the SNR floor — fall back to the least-bad
        // one so the route doesn't simply die. Clearly flagged for logging.
        result.gateIndex        = fallbackGate;
        result.chosenNbr        = fallbackNbr;
        result.chosenScore      = bestFallbackScore;
        result.chosenSnr        = fallbackSnr;
        result.chosenBer        = fallbackBer;
        result.usedFloorFallback = true;
    }

    return result;
}

// ---------------------------------------------------------------------------
// rebuildRoutes
// ---------------------------------------------------------------------------

void MeshNode::rebuildRoutes()
{
    lastRebuildTime = simTime();

    std::function<double(const LinkState&)> costFn;
    if      (strategyParam == "shortest")    costFn = [this](const LinkState& ls){ return linkCost_shortest(ls); };
    else if (strategyParam == "loadbalance") costFn = [this](const LinkState& ls){ return linkCost_loadbalance(ls); };
    else if (strategyParam == "qot")         costFn = [this](const LinkState& ls){ return linkCost_qot(ls); };
    else {
        // ── FIX 1: Global sub-algorithm ─────────────────────────────────────
        // Hybrid mode no longer computes its own local composite score —
        // it simply uses whatever sub-algorithm NetworkMonitor last decided
        // for the whole network, eliminating per-hop inconsistent switching.
        if      (globalSubAlgo == "shortest") costFn = [this](const LinkState& ls){ return linkCost_shortest(ls); };
        else if (globalSubAlgo == "qot")      costFn = [this](const LinkState& ls){ return linkCost_qot(ls); };
        else                                   costFn = [this](const LinkState& ls){ return linkCost_loadbalance(ls); };
    }

    // Local averages are still tracked — NetworkMonitor reads them (via the
    // public getters) to compute the network-wide composite score.
    double sumSnr = 0.0, sumTraffic = 0.0, sumBer = 0.0;
    double minSnr = 999.0;
    int n = 0;
    for (auto& kv : neighbours) {
        sumSnr     += kv.second.snr;
        sumTraffic += kv.second.queueLoad;
        sumBer     += kv.second.ber;
        minSnr      = std::min(minSnr, kv.second.snr);
        n++;
    }
    lastAvgSnr     = (n > 0) ? sumSnr / n     : 0.0;
    lastAvgTraffic = (n > 0) ? sumTraffic / n : 0.0;
    lastAvgBer     = (n > 0) ? sumBer / n     : 0.0;

    std::string newAlgo;
    if (strategyParam == "hybrid")
        newAlgo = algoDisplayName(globalSubAlgo) + " (global hybrid decision)";
    else
        newAlgo = algoDisplayName(strategyParam);

    if (newAlgo != previousActiveAlgo) {
        EV_INFO << "[SWITCH] Node " << nodeId << " : "
                << (previousActiveAlgo.empty() ? std::string("(initial)") : previousActiveAlgo)
                << " -> " << newAlgo << "\n";
        previousActiveAlgo = newAlgo;
    }
    lastActiveAlgo = newAlgo;

    emit(sig_strategySwitch, 1L);

    EV_INFO << "[Node " << nodeId << "] Route rebuild | algorithm: " << lastActiveAlgo << "\n";
    EV_INFO << "    SNR avg=" << lastAvgSnr << "dB (" << classifySnr(lastAvgSnr)
            << "), worst=" << minSnr << "dB\n";
    EV_INFO << "    Traffic avg=" << lastAvgTraffic
            << " (" << classifyTraffic(lastAvgTraffic) << ")\n";
    EV_INFO << "    Error avg BER=" << lastAvgBer
            << " (" << classifyError(lastAvgBer) << ")\n";

    // Build routing table and log full path-selection reasoning per destination
    int numNodes = getNumNodes(getParentModule());
    routingTable.clear();
    for (int dst = 0; dst < numNodes; dst++) {
        if (dst == nodeId) continue;
        HopDecision dec = greedyNextHop(dst, costFn);
        if (dec.gateIndex >= 0) {
            routingTable[dst] = dec.gateIndex;

            std::string floorTag = dec.usedFloorFallback
                ? " [SNR-FLOOR FALLBACK: all neighbours below snrPoor]" : "";

            EV_INFO << "[Node " << nodeId << "] PATH-SELECT to dst=" << dst
                    << " | chosen next-hop=Node" << dec.chosenNbr
                    << " score="    << dec.chosenScore
                    << " SNR="      << dec.chosenSnr << "dB (" << classifySnr(dec.chosenSnr) << ")"
                    << " BER="      << dec.chosenBer << " (" << classifyError(dec.chosenBer) << ")"
                    << " | algorithm=" << lastActiveAlgo << floorTag << "\n";

            for (auto& c : dec.candidates) {
                std::string tag = (c.nbrId == dec.chosenNbr) ? " <<BEST>>" : "";
                if (c.rejectedByFloor) tag += " <<REJECTED: below snrPoor floor>>";
                EV_INFO << "    Candidate Node" << c.nbrId
                        << " distToDst=" << c.distToDst
                        << " linkCost="  << c.linkCost
                        << " SNR="       << c.snr << "dB (" << classifySnr(c.snr) << ")"
                        << " BER="       << c.ber << " (" << classifyError(c.ber) << ")"
                        << " score="     << c.score
                        << tag << "\n";
            }
        }
    }
}

// ---------------------------------------------------------------------------
// triggerImmediateRebuild — FIX 2
// ---------------------------------------------------------------------------

void MeshNode::triggerImmediateRebuild(const char* reason)
{
    if ((simTime() - lastRebuildTime).dbl() < minRebuildGap) return;
    EV_INFO << "[Node " << nodeId << "] IMMEDIATE REBUILD triggered (" << reason << ")\n";
    rebuildRoutes();
}

// ---------------------------------------------------------------------------
// forwardPacket
// ---------------------------------------------------------------------------

void MeshNode::forwardPacket(DataPacket* pkt)
{
    int dst = pkt->dstId;
    if (!routingTable.count(dst)) {
        emit(sig_pktDropped, 1L);
        EV_INFO << "[Node " << nodeId << "] DROPPED pkt#" << pkt->seqNo
                << " to " << dst
                << " no route algorithm=" << lastActiveAlgo
                << " hopCount=" << pkt->hopCount << "\n";
        delete pkt;
        return;
    }

    int g = routingTable[dst];
    gateQueueLen[g]++;

    LinkState* linkInfo = nullptr;
    for (auto& kv : neighbours) {
        if (kv.second.gateIndex == g) { linkInfo = &kv.second; break; }
    }

    double normTraffic = (double)gateQueueLen[g] / queueCapacity;
    if (linkInfo)
        linkInfo->queueLoad = std::min(1.0, normTraffic);
    emit(sig_queueLen, (long)gateQueueLen[g]);

    pkt->strategyUsed = strategyParam;
    pkt->subAlgoUsed  = lastActiveAlgo;

    // Append this node to the hop path
    pkt->hopPath += std::to_string(nodeId) + "->";

    // Track the noisiest link seen so far along this path
    if (linkInfo) {
        pkt->worstLinkSnr = std::min(pkt->worstLinkSnr, linkInfo->snr);
        pkt->worstLinkBer = std::max(pkt->worstLinkBer, linkInfo->ber);
    }

    // ── Best-path explanation at forward time ────────────────────────────────
    if (linkInfo) {
        double lCost = 0.0;
        if      (strategyParam == "shortest")    lCost = linkCost_shortest(*linkInfo);
        else if (strategyParam == "loadbalance") lCost = linkCost_loadbalance(*linkInfo);
        else if (strategyParam == "qot")         lCost = linkCost_qot(*linkInfo);
        else                                      lCost = linkCost_hybrid(*linkInfo);

        EV_INFO << "[Node " << nodeId << "] BEST-PATH pkt#" << pkt->seqNo
                << " dst=" << dst
                << " | next-hop=Node" << linkInfo->neighbourId
                << " | algorithm=" << lastActiveAlgo
                << " | linkCost=" << lCost
                << " | SNR=" << linkInfo->snr << "dB (" << classifySnr(linkInfo->snr) << ")"
                << " | BER=" << linkInfo->ber << " (" << classifyError(linkInfo->ber) << ")"
                << " | queueLoad=" << linkInfo->queueLoad
                << " (" << classifyTraffic(linkInfo->queueLoad) << ")"
                << " | dist=" << linkInfo->distance << "m"
                << " | pathSoFar=" << pkt->hopPath << "\n";
    }

    double linkSnr = linkInfo ? linkInfo->snr : 0.0;
    double linkBer = linkInfo ? linkInfo->ber : 0.0;

    EV_INFO << "[Node " << nodeId << "] FORWARD pkt#" << pkt->seqNo
            << " src=" << pkt->srcId << " dst=" << dst
            << " hopCount=" << pkt->hopCount
            << " algorithm=" << lastActiveAlgo
            << " linkSNR=" << linkSnr << "dB (" << classifySnr(linkSnr) << ")"
            << " traffic=" << gateQueueLen[g] << " (" << classifyTraffic(normTraffic) << ")"
            << " BER=" << linkBer << " (" << classifyError(linkBer) << ")\n";

    double pktBits = pkt->getBitLength();
    sendDelayed(pkt, uniform(0, 0.002), "port$o", g);

    double serviceTime = pktBits / std::max(linkRateBps, 1.0);
    QueueDrainMsg* drain = new QueueDrainMsg();
    drain->gateIndex = g;
    scheduleAt(simTime() + serviceTime, drain);
}

// ---------------------------------------------------------------------------
// sendHello
// ---------------------------------------------------------------------------

void MeshNode::sendHello()
{
    double totalLoad = 0.0;
    for (auto& kv : gateQueueLen) totalLoad += kv.second;
    double avgLoad = neighbours.empty() ? 0.0 :
        totalLoad / (queueCapacity * std::max(1, (int)neighbours.size()));

    for (auto& kv : neighbours) {
        double fadedSnr = kv.second.baseSnr + normal(0.0, fadingStdDev);
        HelloMsg* h    = new HelloMsg();
        h->senderId    = nodeId;
        h->snrToSender = fadedSnr;
        h->queueLoad   = avgLoad;
        send(h, "port$o", kv.second.gateIndex);
    }
}

// ---------------------------------------------------------------------------
// generatePacket
// ---------------------------------------------------------------------------

void MeshNode::generatePacket()
{
    int numNodes = getNumNodes(getParentModule());
    if (numNodes <= 1) return;
    int dst;
    do { dst = intuniform(0, numNodes - 1); } while (dst == nodeId);

    DataPacket* pkt = new DataPacket();
    pkt->srcId        = nodeId;
    pkt->dstId        = dst;
    pkt->seqNo        = seqCounter++;
    pkt->createdAt    = simTime().dbl();
    pkt->hopPath      = "";           // starts empty, nodes append as it travels
    pkt->worstLinkSnr = 999.0;
    pkt->worstLinkBer = 0.0;
    pkt->setByteLength(512);
    pktsGenerated++;
    forwardPacket(pkt);
}
