typedef struct FloatRect {
    float left, top, right, bottom;
} FloatRect;

void recordMenuRect(FloatRect rect, long direction, int dark, long orientation,
                    int keyboard, int touch, void *menu, void *container);
