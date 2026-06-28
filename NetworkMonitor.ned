simple NetworkMonitor
{
    parameters:
        double reportInterval @unit(s) = default(5s);
        int    numNodes = default(16);

        // FIX 1: how often NetworkMonitor recomputes and broadcasts the
        // global Hybrid sub-algorithm decision to every node.
        double algoDecisionInterval @unit(s) = default(2s);

        @display("i=block/control");
}
