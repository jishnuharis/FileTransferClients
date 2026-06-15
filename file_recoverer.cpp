#define NOMINMAX
#include <winsock2.h>
#include <WS2tcpip.h>
#pragma comment(lib, "ws2_32.lib")

#include <iostream>
#include <fstream>
#include <vector>
#include <iomanip>
#include <random>
#include <algorithm>
#include <stdexcept>
#include <conio.h>
#include <string>

using namespace std;

string getHiddenInput(const char* prompt) {
    cout << prompt;
    string s;
    while (true) {
        int ch = _getch();
        if (ch == '\r' || ch == '\n') {
            cout << "\n";
            break;
        }

        if (ch==8) {
            if (!s.empty()) {
                s.pop_back();
                cout << "\b \b";
            }
            continue;
        }
        s.push_back((char)ch);
        cout << '*';
    }

    return s;
}

unsigned int keyToSeed(const string& key) {
    hash<string> hasher;
    return static_cast<unsigned int>(hasher(key));
}

void applyNoiseXOR(vector<unsigned char>& data, uint32_t seed) {
    mt19937 rng(seed);

    for (auto& byte : data) {
        unsigned char noise= static_cast<unsigned char>(rng() & 0xFF);
        byte ^= noise;
    }
}

unsigned char rotateLeft(unsigned char b, int r) {
    return (b << r) | (b >> (8 - r));
}

void reverseRotateBlocks(vector<vector<unsigned char>>& blocks, size_t seed) {
    mt19937 rng(seed);
    uniform_int_distribution<int> dist(1, 7);

    for (auto& block : blocks) {
        int rot = dist(rng);
        for (auto& byte : block) byte = rotateLeft(byte, rot);
    }
}

vector<unsigned char> mergeBlocks(const vector<vector<unsigned char>>& blocks) {
    vector<unsigned char> result;
    for (const auto& block : blocks) {
        result.insert(result.end(), block.begin(), block.end());
    }
    return result;
}

vector<size_t> shuffleIndices(size_t count, unsigned int seed) {
    vector<size_t> indices(count);
    for (size_t i = 0; i < count; i++) indices[i] = i;

    mt19937 rng(seed);
    shuffle(indices.begin(), indices.end(), rng);

    return indices;
}

bool recvAll(SOCKET sock, char* buffer, size_t length) {
    size_t received = 0;

    while (received < length) {
        int bytes = recv(sock, buffer + received, length - received, 0);
        if (bytes <= 0) return false;
        received += bytes;
    }
    return true;
}


void writeBinFile(const string& filename, const vector<unsigned char>& data) {
    ofstream file(filename, ios::binary);
    if (!file) throw runtime_error("Failed to open the file.");

    file.write(reinterpret_cast<const char*>(data.data()), data.size());
}

int main() {
    string key;
    string format;
    key = getHiddenInput("Key: ");
    cout << "File Format(eg. .txt): ";
    cin >> format;
    unsigned int seed = keyToSeed(key);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    cout << "Attempting to connect to the Server...\n";
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        cout << "Socket Creation Failed\n";
        WSACleanup();
        return 1;
    }

    struct hostent* host = gethostbyname("gondola.proxy.rlwy.net");

    if(!host) {
        cout << "DNS resolution failed\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(47370);
    memcpy(&server.sin_addr, host->h_addr_list[0], host->h_length);

    if (connect(sock, (sockaddr*)&server, sizeof(server)) == SOCKET_ERROR) {
        cout << "Connection Failed\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    cout << "Connected to the Server.\n";
    cout << "Waiting for the Sender...\n";
    const char* role = "RECEIVER";
    send(sock, role, strlen(role), 0);

    uint64_t blockCount;
    if (!recvAll(sock, (char*)&blockCount, sizeof(blockCount))) {
        cout << "Failed to receive block count\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    if (blockCount == 0 || blockCount > (1ull << 32)) {
        cout << "Invalid blockCount\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    vector<vector<unsigned char>> blocks;
    blocks.reserve(static_cast<size_t>(blockCount));

    cout << "Receiving the data blocks from the server...\n";
    for (uint64_t i = 0; i < blockCount; i++) {
        uint64_t blockSize;
        if (!recvAll(sock, (char*)&blockSize, sizeof(blockSize))) {
            cout << "Failed to receive block size at i=" << i << "\n";
            closesocket(sock);
            WSACleanup();
            return 1;
        }

        if (blockSize == 0 || blockSize > (1ull << 30)) {
            cout << "Invalid blockSize\n";
            closesocket(sock);
            WSACleanup();
            return 1;
        }

        vector<unsigned char> block(static_cast<size_t>(blockSize));
        if (!recvAll(sock, (char*)block.data(), blockSize)) {
            cout << "Failed to receive block data at i=" << i << "\n";
            closesocket(sock);
            WSACleanup();
            return 1;
        }

        blocks.push_back(move(block));
    }

    cout << "Rotating the data blocks in reverse...\n";
    reverseRotateBlocks(blocks, seed);

    auto indices = shuffleIndices(blocks.size(), seed);
    vector<vector<unsigned char>> original(blocks.size());

    cout << "Merging and writing the shuffled data into the file...\n";
    auto shuffled_data = mergeBlocks(blocks);
    writeBinFile("shuffled_data files\\shuffled_file" + format, shuffled_data);

    for (size_t i = 0; i < indices.size(); i++) {
        original[indices[i]] = blocks[i];
    }

    cout << "Merging all the data into a structural form...\n";
    auto recoveredData = mergeBlocks(original);

    cout << "Writing the pre noise data into the file...\n";
    writeBinFile("pre_noise files\\pre_noise" + format, recoveredData);

    cout << "Re-applying same noise to data...\n";
    applyNoiseXOR(recoveredData, seed);

    cout << "Writing the de-obfuscated data into the file...\n";
    writeBinFile("post_noise files\\post_noise" + format, recoveredData);

    shutdown(sock, SD_SEND);
    closesocket(sock);
    WSACleanup();

    cout << "File Recovered successfully...\n";
    return 0;
}