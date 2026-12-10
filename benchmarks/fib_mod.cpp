#include <cstdio>
int main() {
    int a = 0;
    int b = 1;
    int n = 50000000;
    for (int i = 0; i < n; i++) {
        int t = (a + b) % 1000000007;
        a = b;
        b = t;
    }
    std::printf("%d\n", a);
    return 0;
}
