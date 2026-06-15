#define _WIN32_WINNT 0x0600
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

#include <iostream>
#include <fstream>
#include <vector>
#include <iomanip>
#include <random>
#include <algorithm>
#include <stdexcept>
#include <chrono>
#include <conio.h>
#include <string>

using namespace std; 
using namespace chrono;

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

bool recvLine(SOCKET s, string& out) {
    out.clear();
    char ch;
    while (true) {
        int n = recv(s, &ch, 1, 0);
        if (n <= 0) return false;
        if (ch == '\n') break;
        out.push_back(ch);
    }
    return true;
}


vector<unsigned char> readBinFile(const string&filename) {
    ifstream file(filename, ios::binary);
    
    if (!file) {
        throw runtime_error("Failed to open the file.");
    }

    file.seekg(0, ios::end);
    streamsize size = file.tellg();
    file.seekg(0, ios::beg);

    vector<unsigned char> buffer(size);
    file.read(reinterpret_cast<char*>(buffer.data()), size);

    return buffer;
}

vector<size_t> generateBlockSizes(size_t dataSize, unsigned int seed) {
    mt19937 rng(seed);
    uniform_int_distribution<size_t> dist(64, 512);

    vector<size_t> blocks;
    size_t remaining = dataSize;

    while (remaining > 0)
    {
        size_t block = min(dist(rng), remaining);
        blocks.push_back(block);
        remaining -= block;
    }
    
    return blocks;
}

vector<vector<unsigned char>> splitIntoBlocks(const vector<unsigned char>& data, const vector<size_t>& blockSizes) {
    vector<vector<unsigned char>> blocks;
    size_t offset = 0;

    for (size_t size : blockSizes) {
        blocks.emplace_back(data.begin() + offset, data.begin() + offset + size);
        offset += size;
    }

    return blocks;
}

vector<size_t> shuffleIndices(size_t count, unsigned int seed) {
    vector<size_t> indices(count);
    for (size_t i = 0; i < count; i++) indices[i] = i;

    mt19937 rng(seed);
    shuffle(indices.begin(), indices.end(), rng);

    return indices;
}

vector<vector<unsigned char>> applyShuffle(const vector<vector<unsigned char>>& blocks, const vector<size_t>& indices) {
    vector<vector<unsigned char>> shuffled(blocks.size());
    for (size_t i = 0; i < indices.size(); i++) {
        shuffled[i] = blocks[indices[i]];
    }

    return shuffled;
}

unsigned char rotateRight(unsigned char b, int r) {
    return (b >> r) | (b << (8 - r));
}

void rotateBits(vector<vector<unsigned char>>& blocks, unsigned int seed) {
    mt19937 rng(seed);
    uniform_int_distribution<int> dist(1, 7);

    for (auto& block : blocks) {
        int rot = dist(rng);
        for (auto& byte : block) byte = rotateRight(byte, rot);
    }
}

void applyNoiseXOR(vector<unsigned char>& data, uint32_t seed) {
    mt19937 rng(seed);

    for (auto& byte : data) {
        unsigned char noise= static_cast<unsigned char>(rng() & 0xFF);
        byte ^= noise;
    }
}


void printHex(const vector<unsigned char>& data, size_t limit = 64) {
    for (size_t i = 0; i < data.size() && i < limit; i++) {
        cout << hex << setw(2) << setfill('0') << static_cast<int>(data[i]) << " ";
    }
    cout << dec << endl;
}

bool sendAll(SOCKET sock, const char* data, size_t len) {
    size_t total = 0;
    while (total < len) {
        int sent = send(sock, data + total, len - total, 0);
        if (sent <= 0) return false;
        total += sent;
    }
    return true;
}

int main() {
    string key;
    string file;
    cout << "File Name: ";
    getline(cin, file);
    key = getHiddenInput("Key: ");
    unsigned int seed = keyToSeed(key);
    cout << "Reading the file...\n";
    auto data = readBinFile(file);

    cout << "Applying noise to data...\n";
    applyNoiseXOR(data, seed);

    cout << "Generating block size and splitting the data into blocks...\n";
    auto blockSizes = generateBlockSizes(data.size(), seed);
    auto blocks = splitIntoBlocks(data, blockSizes);

    cout << "Shuffiling blocks...\n";
    auto indices = shuffleIndices(blocks.size(), seed);
    blocks = applyShuffle(blocks, indices);

    cout << "Rotating Bits in the data...\n";
    rotateBits(blocks, seed);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    cout << "Attempting to connect to the Server...\n";
    struct hostent* host = gethostbyname("gondola.proxy.rlwy.net");
    if (!host) {
        cout << "DNS Resolution failed\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(47370);
    memcpy(&server.sin_addr, host->h_addr_list[0], host->h_length);

    if (connect(sock, (sockaddr*)&server, sizeof(server)) == SOCKET_ERROR) {
        cout << "Connection failed\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    uint64_t bc = blocks.size();

    const char* role = "SENDER";
    sendAll(sock, role, strlen(role));

    string status;
    if (!recvLine(sock, status)) {
        cout << "Server busy or it is closed\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    if (status != "START") {
        cout << "No receiver available: " << status << "\n";
        closesocket(sock);
        WSACleanup();
        return 1;
    }

    auto start = high_resolution_clock::now();

    cout << "Connected to server.\n";
    sendAll(sock, (char*)&bc, sizeof(bc));
    cout << "Sending the data to the Server...\n";
    for (const auto& block : blocks) {
        uint64_t blockSize = block.size();
        sendAll(sock, (char*)&blockSize, sizeof(blockSize));
        sendAll(sock, (char*)block.data(), blockSize);
    }

    auto end = high_resolution_clock::now();
    duration<double> elapsed = end - start;
    double seconds = elapsed.count();

    double totalBytes = static_cast<double>(data.size());
    double totalMB = totalBytes / (1024.0 * 1024.0);
    double MBps = totalMB / seconds;
    double Mbps = MBps * 8.0;

    cout << "Sent " << totalMB << " MB in " << seconds << " s\n";
    cout << "Speed: " << MBps << " MB/s, " << Mbps << " Mbps\n";


    shutdown(sock, SD_SEND);
    closesocket(sock);
    WSACleanup();

    cout << "File sent successfully...\n";
    return 0;
    
}