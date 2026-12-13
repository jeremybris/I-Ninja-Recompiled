// Linux: no system link. The XNet calls are left to the recompiled code, which finds no network; a game that needs
// it has xnet.cpp to port to BSD sockets.
namespace xnet {
void CloseSockets() {}
}  // namespace xnet
