simple MeshNode
{
    parameters:
        int nodeId;
        double txPower @unit(dBm) = default(3dBm);
        double noiseFigure @unit(dB) = default(5dB);
        double snrThresholdGood @unit(dB) = default(20dB);
        double snrThresholdPoor @unit(dB) = default(12dB);
        double queueCapacity = default(100);
        string routingStrategy = default("hybrid");

        double wSnr     = default(0.4);
        double wErr     = default(0.3);
        double wTraffic = default(0.3);

        double areaSize             = default(900);
        double positionJitterFactor = default(0.45);

        double fadingStdDev @unit(dB) = default(5dB);

        double linkRateBps = default(200000);

        double trafficMeanInterval @unit(s) = default(0.4s);
        bool   allNodesGenerate     = default(true);
        double burstProbability     = default(0.3);
        double burstMultiplier      = default(5.0);
        double burstCheckInterval @unit(s) = default(8s);
        double burstDuration @unit(s)      = default(3s);

        // Hard stop for all node-driven activity — ensures communication
        // does not continue indefinitely, independent of sim-time-limit.
        double simStopTime @unit(s) = default(290s);

        // FIX 2: minimum gap between reactive immediate route rebuilds,
        // so a string of poor-SNR packets can't storm rebuildRoutes().
        double minRebuildGap @unit(s) = default(0.3s);

        @display("i=device/antennatower;bgb=50,50");
    gates:
        inout port[];
}
