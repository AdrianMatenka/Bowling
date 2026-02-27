#include "raylib.h"

#if defined(_WIN32)           
    #define NOGDI             
    #define NOUSER            
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <zlib.h>

#if defined(_WIN32)         
    #undef stdcall           
#endif

#include <iostream>
#include <string>
#include <vector>
#include "rlgl.h"
#include <deque>
#include "raymath.h"
#include "cmath"

using namespace std;

#pragma comment(lib, "ws2_32.lib")

struct BowlingPin {
    Vector3 position;
    Vector3 velocity;   
    Vector3 angularVel; 
    Vector3 rotation;  
    Vector3 currentUp;
    bool isDown;
};

struct DSUClient
{
    SOCKET sock;
    sockaddr_in phoneAddr;
    bool connected = false;
    int frameCounter = 0;

    bool buttonA = false, buttonB = false, plus = false,
        minus = false, home = false, two = false, one = false,
        dright = false, dleft = false, dup = false, ddown = false;

    float accX = 0, accY = 0, accZ = 0;
    float gyroPitch = 0, gyroRoll = 0, gyroYaw = 0;

    deque<float> accSmoothX, accSmoothY, accSmoothZ;
    deque<float> gyroSmoothP, gyroSmoothR, gyroSmoothY;
    const int windowSize = 20;
    
    uint32_t clientID = 0x12345678;

    bool Init(const char* ip)
    {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
            return false;

        sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);

        unsigned long mode = 1;
        ioctlsocket(sock, FIONBIO, &mode);

        sockaddr_in local = {};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = INADDR_ANY;
        local.sin_port = htons(0);

        if (bind(sock, (sockaddr*)&local, sizeof(local)) != 0)
            return false;

        phoneAddr.sin_family = AF_INET;
        phoneAddr.sin_port = htons(26760);
        inet_pton(AF_INET, ip, &phoneAddr.sin_addr);

        return true;
    }

    void FillCRC(unsigned char* data, int len)
    {
        *(uint32_t*)(data + 8) = 0;

        uint32_t crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, data, len);

        *(uint32_t*)(data + 8) = crc;
    }

    void SendDataRequest()
    {
        unsigned char packet[28] = {};

        packet[0] = 'D';
        packet[1] = 'S';
        packet[2] = 'U';
        packet[3] = 'C';

        *(uint16_t*)(packet + 4) = 0x03E9;
        *(uint16_t*)(packet + 6) = 12;

        *(uint32_t*)(packet + 12) = clientID;

        *(uint32_t*)(packet + 16) = 0x100002;

        packet[20] = 0;

        FillCRC(packet, 28);

        sendto(sock, (char*)packet, 28, 0,
            (sockaddr*)&phoneAddr, sizeof(phoneAddr));
    }

    float ApplySMA(deque<float>& buffer, float newValue) {
        buffer.push_back(newValue);
        if (buffer.size() > windowSize) buffer.pop_front();

        float sum = 0;
        for (float v : buffer) sum += v;
        return sum / buffer.size();
    }

    void Update()
    {
        if (frameCounter % 60 == 0) {
            SendDataRequest();
        }
        frameCounter++;

        unsigned char buffer[1024];

        sockaddr_in from;
        int fromLen;

        while (true)
        {
            fromLen = sizeof(from);

            int result = recvfrom(sock,
                (char*)buffer,
                sizeof(buffer),
                0,
                (sockaddr*)&from,
                &fromLen);

            if (result == SOCKET_ERROR)
            {
                int err = WSAGetLastError();
                if (err == WSAEWOULDBLOCK)
                    break;

                printf("Socket error: %d\n", err);
                break;
            }

            if (result >= 20)
            {
                uint32_t msgType = *(uint32_t*)(buffer + 16);

                if (msgType == 0x100002)
                {
                    connected = true;

                    dup = (buffer[36] & 0x10) != 0;
                    ddown = (buffer[36] & 0x40) != 0;
                    dright = (buffer[36] & 0x20) != 0;
                    dleft = (buffer[36] & 0x80) != 0; 

                    plus = (buffer[36] & 0x08) != 0;
                    minus = (buffer[36] & 0x01) != 0;

                    buttonA = (buffer[37] & 0x40) != 0;
                    buttonB = (buffer[37] & 0x80) != 0;
                    two = (buffer[37] & 0x20) != 0;
                    one = (buffer[37] & 0x10) != 0;

                    home = (buffer[38] & 0x01) != 0;

                    float rawX, rawY, rawZ;
                    memcpy(&rawX, buffer + 76, 4);
                    memcpy(&rawY, buffer + 80, 4);
                    memcpy(&rawZ, buffer + 84, 4);

                    accX = ApplySMA(accSmoothX, rawX);
                    accY = ApplySMA(accSmoothY, rawY);
                    accZ = ApplySMA(accSmoothZ, rawZ);

                    rawX = 0; rawY = 0; rawZ = 0;
                    memcpy(&rawX, buffer + 88, 4);
                    memcpy(&rawY, buffer + 92, 4);
                    memcpy(&rawZ, buffer + 96, 4);

                    gyroPitch = ApplySMA(gyroSmoothP, rawX);
                    gyroRoll = ApplySMA(gyroSmoothR, rawY);
                    gyroYaw = ApplySMA(gyroSmoothY, rawZ);
                }
            }
            //printf("Received %d bytes\n", result);
            //printf("MsgType: %08X\n", *(uint32_t*)(buffer + 16));
        }
    }
};

struct {
    const int screenWidth = 800;
    const int screenHeight = 450;

    int frameCounter = 0;

    DSUClient UDP;

    Camera camera = { 0 };

    float laneLeft = 29.25f - 1.55f;
    float laneRight = 29.25f + 1.55f;

    float radiusDown = 0.12f;
    float radiusUp = 0.07f;
    float radiusMid = 0.065;
    float offsetDown = 0.2f;
    float offsetMid = 0.44f;
    float offsetUp = 0.68f;
    float ballRadius = 0.226f;

    bool drawSphere = true;

    Model pinModel;
    Model ballModel;
    Model bowlingAlley;
    vector<BowlingPin> pins;
    Vector3 bowlingAlleyPos = { 0.0f, 0.0f, 0.0f };
    Matrix rot = { 0.0f, 1.0f, 0.0f };

    Vector3 ballPosition = { 29.25f, 0.0f, 5.0f };
    Vector3 ballVelocity = { 0.0f, 0.0f, 0.0f };
    bool ballLaunched = false;
    float ballSpin = 0.0f;

} config;

void pinsPos() {
    float spacingX = 0.7f;
    float spacingZ = 0.7f;
    float startZ = -42.0f; 
    float offsetX = 29.25f;

    for (int row = 0; row < 4; row++) {
        for (int i = 0; i <= row; i++) {
            BowlingPin p;
            p.position = {
                (i * spacingX) - (row * spacingX * 0.5f) + offsetX,
                0.0f,
                startZ - (row * spacingZ)
            };
            p.rotation = { 0, 0, 0 };
            p.velocity = {0};
            p.angularVel = {0};
            p.isDown = false;
            config.pins.push_back(p);
        }
    }
}

void Init() {
    string phoneIP = "192.168.1.100";

    if (!config.UDP.Init(phoneIP.c_str())) {
        printf("Blad inicjalizacji UDP!\n");
    }

    /*Matrix corrZ = MatrixRotateZ(-30.0f * DEG2RAD);
    Matrix baseRot = MatrixRotateX(-90.0f * DEG2RAD);
    Matrix corrX = MatrixRotateX(-10.0f * DEG2RAD);

    config.rot = MatrixMultiply(baseRot, corrZ);
    config.rot = MatrixMultiply(config.rot, corrX);*/


    config.pinModel = LoadModel("resources/10492_Bowling Pin_v1_max2011_iteration-2.obj");
    config.ballModel = LoadModel("resources/10491_Bowling Ball_v1_max8_iteration-2.obj");
    config.bowlingAlley = LoadModel("resources/Bowling_alley.obj");
    pinsPos();

    config.ballModel.transform = MatrixRotateX(-90.0f * DEG2RAD);

    config.camera.position = { 29.25f, 2.5f, 7.0f };
    config.camera.target = config.pins[0].position;
    config.camera.up = { 0.0f, 1.0f, 0.0f };
    config.camera.fovy = 30.0f;
    config.camera.projection = CAMERA_PERSPECTIVE;
}

void DrawParam() {

    DrawText(TextFormat(
        "ButtonA: %s\nButtonB: %s\n2: %s\n1: %s\nHOME: %s\nD_RIGHT %s\nD_LEFT %s\nD_UP %s\nD_DOWN %s\nPLUS: %s\nMINUS %s\n",
        config.UDP.buttonA ? "ON" : "OFF",
        config.UDP.buttonB ? "ON" : "OFF",
        config.UDP.two ? "ON" : "OFF",
        config.UDP.one ? "ON" : "OFF",
        config.UDP.home ? "ON" : "OFF",
        config.UDP.dright ? "ON" : "OFF",
        config.UDP.dleft ? "ON" : "OFF",
        config.UDP.dup ? "ON" : "OFF",
        config.UDP.ddown ? "ON" : "OFF",
        config.UDP.plus ? "ON" : "OFF",
        config.UDP.minus ? "ON" : "OFF"
    ), 200, 100, 20, WHITE);

    DrawText(TextFormat("AccX: %.3f\nAccY: %.3f\nAccZ: %.3f\nGyroX: %.3f\nGyroY: %.3f\nGyroZ: %.3f",
        config.UDP.accX, config.UDP.accY, config.UDP.accZ
        , config.UDP.gyroPitch, config.UDP.gyroRoll, config.UDP.gyroYaw
    ), 400, 100, 20, WHITE);
}

void reset() {
    config.ballPosition = { 29.25f, 0.0f, 5.0f };
    config.ballVelocity = { 0.0f, 0.0f, 0.0f };
    config.ballLaunched = false;
}

void keyboard() {
    if (IsKeyPressed(KEY_TAB)) {
        ToggleBorderlessWindowed();
    }
    if (IsKeyPressed(KEY_R)) {
        reset();
    }
    if (IsKeyPressed(KEY_T)) {
        config.drawSphere = !config.drawSphere;
    }
}

bool checkCollision(Vector3 pos1, float radius1, Vector3 pos2, float radius2) {
    float distSq = Vector3DistanceSqr(pos1, pos2);
    float sumRadiusSq = (radius1 + radius2) * (radius1 + radius2);

    return distSq <= sumRadiusSq;
}

void sphereUpdate() {
    Vector3 baseUp = { 0.0f, 0.0f, 1.0f };
    float dt = GetFrameTime();

    for (auto& p : config.pins) {
        p.position = Vector3Add(p.position, Vector3Scale(p.velocity, dt));
        p.velocity = Vector3Scale(p.velocity, 0.97f);

        p.rotation.x += p.angularVel.x * dt;
        p.rotation.y += p.angularVel.y * dt;
        p.rotation.z += p.angularVel.z * dt;
        p.angularVel = Vector3Scale(p.angularVel, 0.90f);

        if (abs(p.rotation.x) > 0.1f || abs(p.rotation.z) > 0.1f) {
            p.angularVel.x += (p.rotation.x > 0 ? 1.0f : -1.0f) * dt * 5.0f;
        }

        if (p.rotation.x > 1.57f) {
            p.rotation.x = 1.57f;
            p.angularVel.x = 0;
        }
        if (p.rotation.x < -1.57f) {
            p.rotation.x = -1.57f;
            p.angularVel.x = 0;
        }

        Matrix physicsRot = QuaternionToMatrix(QuaternionFromEuler(p.rotation.x, 0, p.rotation.z));
        p.currentUp = Vector3Transform({ 0, 1, 0 }, physicsRot);

        p.velocity *= 0.8;
        if (p.position.y < 0.0f) {
            p.position.y = 0.0f;
            p.velocity.y = 0.0f;
        }
        if (p.position.x < config.laneLeft) {
            p.velocity.x = -p.velocity.x;
        }
        if (p.position.x > config.laneRight) {
            p.velocity.x = -p.velocity.x;
        }
    }
}

void ballLogic() {
    static bool lastButtonB = false;

    if (!config.ballLaunched) {
        if (config.UDP.dleft) { config.ballPosition.x > config.laneLeft ? config.ballPosition.x -= 0.05f : config.ballPosition.x = config.laneLeft; }
        if (config.UDP.dright) { config.ballPosition.x < config.laneRight ? config.ballPosition.x += 0.05f : config.ballPosition.x = config.laneRight; }

        bool buttonReleased = (lastButtonB == true && config.UDP.buttonB == false);

        if (buttonReleased) {
            float swingForce = abs(config.UDP.gyroYaw);

            if (config.UDP.gyroYaw > 3.0f) {
                config.ballLaunched = true;

                config.ballVelocity.z = -config.UDP.gyroYaw * 0.4f;

                config.ballSpin = config.UDP.accX * 0.25f;
                config.ballVelocity.x += config.ballSpin;
            }
        }

        lastButtonB = config.UDP.buttonB;
    }
    else {
        if (config.ballPosition.x < config.laneLeft || config.ballPosition.x > config.laneRight ) {
            if (config.ballPosition.y >= 0.0f) {
                config.ballPosition.y -= 0.1f; 
                config.ballVelocity.x = 0;
                config.ballSpin = 0;
            }

            if (config.ballPosition.x < config.laneLeft - 0.23f) config.ballPosition.x = config.laneLeft - 0.15f;
            if (config.ballPosition.x > config.laneRight + 0.23f) config.ballPosition.x = config.laneRight + 0.15f;
        }

        if (config.ballPosition.z < -46.0f) {
            config.ballLaunched = false;
            config.ballPosition.y -= 1.0f;
            config.ballPosition.z = -46.4f;
            config.ballVelocity.x = 0;
            config.ballVelocity = { 0.0f, 0.0f, 0.0f };
        }
    }

    if (config.ballLaunched) {
        config.ballPosition.x += config.ballVelocity.x * GetFrameTime();
        config.ballPosition.y += config.ballVelocity.y * GetFrameTime();
        config.ballPosition.z += config.ballVelocity.z * GetFrameTime();
    }

    Vector3 ballPos = { config.ballPosition.x, config.ballPosition.y + config.ballRadius , config.ballPosition.z };
    for (auto& p : config.pins) {
        if (checkCollision(ballPos, config.ballRadius, p.position + (p.currentUp * config.offsetDown), config.radiusDown)) {
            Vector3 direction = Vector3Subtract(p.position + (p.currentUp * config.offsetDown), ballPos);
            float distance = Vector3Length(direction);
            float sumRadii = config.ballRadius + config.radiusDown;
            if (distance == 0) distance = 0.1f; 

            Vector3 normal = Vector3Scale(direction, 1.0f / distance);
            float overlap = sumRadii - distance;

            p.position = Vector3Add(p.position, Vector3Scale(normal, overlap));

            float ballSpeed = Vector3Length(config.ballVelocity);
            p.velocity = Vector3Scale(normal, ballSpeed * 0.3f); 
            p.angularVel.x = normal.z * ballSpeed * 25.0f;
            p.angularVel.z = -normal.x * ballSpeed * 25.0f;

            config.ballVelocity = Vector3Scale(config.ballVelocity, 0.90f);

            p.isDown = true;
        }
        if (checkCollision(ballPos, config.ballRadius, p.position + (p.currentUp * config.offsetMid), config.radiusMid)) {
            Vector3 direction = Vector3Subtract(p.position + (p.currentUp * config.offsetMid), ballPos);
            float distance = Vector3Length(direction);
            float sumRadii = config.ballRadius + config.radiusMid;
            if (distance == 0) distance = 0.1f;

            Vector3 normal = Vector3Scale(direction, 1.0f / distance);
            float overlap = sumRadii - distance;

            float ballSpeed = Vector3Length(config.ballVelocity);
            p.angularVel.x += normal.z * ballSpeed * 0.15f;
            p.angularVel.z += -normal.x * ballSpeed * 0.15f;
        }
        if (checkCollision(ballPos, config.ballRadius, p.position + (p.currentUp * config.offsetUp), config.radiusUp)) {
            Vector3 direction = Vector3Subtract(p.position + (p.currentUp * config.offsetUp), ballPos);
            float distance = Vector3Length(direction);
            float sumRadii = config.ballRadius + config.radiusUp;
            if (distance == 0) distance = 0.1f;

            Vector3 normal = Vector3Scale(direction, 1.0f / distance);
            float overlap = sumRadii - distance;

            float ballSpeed = Vector3Length(config.ballVelocity);
            p.angularVel.x += normal.z * ballSpeed * 0.3f;
            p.angularVel.z += -normal.x * ballSpeed * 0.3f;
        }
    }
}

int main(void)
{
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(config.screenWidth, config.screenHeight, "Bowling");

    SetTargetFPS(60);


    Init();

    while (!WindowShouldClose())
    {
        config.UDP.Update();

        keyboard();

        UpdateCamera(&config.camera, CAMERA_FREE);

        ballLogic();

        sphereUpdate();

        DisableCursor();

        BeginDrawing();


            ClearBackground(RAYWHITE);

                BeginMode3D(config.camera);

                    DrawModel(config.bowlingAlley, config.bowlingAlleyPos, 2.5f, WHITE);

                    DrawModel(config.ballModel, config.ballPosition, 0.02f, WHITE);
                    DrawSphere({config.ballPosition.x, config.ballPosition.y + 0.224f , config.ballPosition.z}, config.ballRadius, RED);

                    for (auto& p : config.pins) {

                        Matrix matPhysics = QuaternionToMatrix(QuaternionFromEuler(p.rotation.x, p.rotation.y, p.rotation.z));

                        Matrix matFix = MatrixRotateX(-90.0f * DEG2RAD);

                        config.pinModel.transform = MatrixMultiply(matFix, matPhysics);

                        float heightOffset = fabsf(sinf(p.rotation.x)) * 0.065f;
                        float sideOffset = fabsf(sinf(p.rotation.z)) * 0.065f;
                        Vector3 drawPos = p.position;
                        drawPos.y += (heightOffset + sideOffset);

                        DrawModel(config.pinModel, drawPos, 0.02f, WHITE);

                        DrawSphere(drawPos + (p.currentUp * config.offsetDown), config.radiusDown, RED);
                        DrawSphere(drawPos + (p.currentUp * config.offsetMid), config.radiusMid, RED);
                        DrawSphere(drawPos + (p.currentUp * config.offsetUp), config.radiusUp, RED);
                    }

                EndMode3D();

        DrawParam();

        DrawText(TextFormat("%.3f", config.pins[0].rotation.x), 700, 100, 20, WHITE);

        EndDrawing();
    }
    closesocket(config.UDP.sock);
    WSACleanup();

    CloseWindow();
    return 0;
}
