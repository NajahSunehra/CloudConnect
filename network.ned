network cloudconnect_project
{
    @display("bgb=900,900");
    submodules:
        node[16]: MeshNode {
            nodeId = index;
        }
        monitor: NetworkMonitor {
            numNodes = 16;
        }
    connections:
        node[0].port++ <--> {delay=0.5ms;} <--> node[1].port++;
        node[1].port++ <--> {delay=0.5ms;} <--> node[2].port++;
        node[2].port++ <--> {delay=0.5ms;} <--> node[3].port++;
        node[4].port++ <--> {delay=0.5ms;} <--> node[5].port++;
        node[5].port++ <--> {delay=0.5ms;} <--> node[6].port++;
        node[6].port++ <--> {delay=0.5ms;} <--> node[7].port++;
        node[8].port++ <--> {delay=0.5ms;} <--> node[9].port++;
        node[9].port++ <--> {delay=0.5ms;} <--> node[10].port++;
        node[10].port++ <--> {delay=0.5ms;} <--> node[11].port++;
        node[12].port++ <--> {delay=0.5ms;} <--> node[13].port++;
        node[13].port++ <--> {delay=0.5ms;} <--> node[14].port++;
        node[14].port++ <--> {delay=0.5ms;} <--> node[15].port++;
        node[0].port++ <--> {delay=0.5ms;} <--> node[4].port++;
        node[1].port++ <--> {delay=0.5ms;} <--> node[5].port++;
        node[2].port++ <--> {delay=0.5ms;} <--> node[6].port++;
        node[3].port++ <--> {delay=0.5ms;} <--> node[7].port++;
        node[4].port++ <--> {delay=0.5ms;} <--> node[8].port++;
        node[5].port++ <--> {delay=0.5ms;} <--> node[9].port++;
        node[6].port++ <--> {delay=0.5ms;} <--> node[10].port++;
        node[7].port++ <--> {delay=0.5ms;} <--> node[11].port++;
        node[8].port++ <--> {delay=0.5ms;} <--> node[12].port++;
        node[9].port++ <--> {delay=0.5ms;} <--> node[13].port++;
        node[10].port++ <--> {delay=0.5ms;} <--> node[14].port++;
        node[11].port++ <--> {delay=0.5ms;} <--> node[15].port++;
        node[0].port++ <--> {delay=0.7ms;} <--> node[5].port++;
        node[1].port++ <--> {delay=0.7ms;} <--> node[6].port++;
        node[2].port++ <--> {delay=0.7ms;} <--> node[7].port++;
        node[4].port++ <--> {delay=0.7ms;} <--> node[9].port++;
        node[5].port++ <--> {delay=0.7ms;} <--> node[10].port++;
        node[6].port++ <--> {delay=0.7ms;} <--> node[11].port++;
        node[8].port++ <--> {delay=0.7ms;} <--> node[13].port++;
        node[9].port++ <--> {delay=0.7ms;} <--> node[14].port++;
        node[10].port++ <--> {delay=0.7ms;} <--> node[15].port++;
}