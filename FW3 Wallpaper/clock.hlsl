cbuffer Clock : register(b0) {
    float2 relativeSize;
    float phase;
    uint options;
    uint2 beforeTime;
    uint2 afterTime;
    uint4 date;
};
Texture2D<float> digits : register(t0);
Texture2D<float4> widgetBoard : register(t1);
SamplerState digitSampler : register(s0);

struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

Vertex vertex(uint id : SV_VertexID) {
    Vertex v;
    v.uv = float2((id << 1) & 2, id & 2);
    v.position = float4(v.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return v;
}

float4 dashboard(Vertex input) : SV_Target {
    return float4(widgetBoard.Load(int3(input.position.xy, 0)).rgb, 1);
}

float rim(float2 p, float2 size, float radius) {
    float2 edge = abs(p) - size + radius;
    return length(max(edge, 0)) + min(max(edge.x, edge.y), 0) - radius;
}

float mask(float distance) {
    return 1 - smoothstep(-.0015, .0015, distance);
}

uint hourText(uint hour) {
    return (options & 8) ? (hour + 11) % 12 + 1 : hour;
}

float glyph(float2 p, float2 size, uint value) {
    float2 uv = p / size + .5;
    if (any(uv < 0) || any(uv >= 1)) return 0;
    return digits.SampleLevel(digitSampler, float2((value + uv.x) / 20, uv.y), 0);
}

float plate(float2 p, uint value, float shade) {
    const float2 size = float2(.240, .470);
    const float ink = glyph(p, size, value);
    const float upperInk = glyph(p - float2(0, .0023), size, value);
    const float lowerInk = glyph(p + float2(0, .0023), size, value);
    const float light = .135 - .042 * abs(p.y) - .030 * p.y - .015 * p.x;
    const float recess = max(0, ink - upperInk);
    const float bevel = max(0, lowerInk - ink);
    return (lerp(light, .88 + .05 * p.y, ink) - .36 * recess + .17 * bevel) * shade;
}

float3 calendar(float2 p, float noise, float background) {
    const float caseHalfWidth = 1.025;
    const float gap = .025;
    const float fromLeft = p.x + caseHalfWidth;
    if (fromLeft < 0 || fromLeft >= 2 * caseHalfWidth) return background.xxx;

    const uint fields = countbits(options & 7);
    const float width = (2 * caseHalfWidth - (fields - 1) * gap) / fields;
    const uint index = (uint)(fromLeft / (width + gap));
    const float2 at = float2(fromLeft - index * (width + gap) - width * .5, p.y);
    const float edge = rim(at, float2(width * .5, .062), .022);
    if (edge > .002) return background.xxx;

    const float2 size = float2(.056, .101);
    const float2 suffix = float2(.089, .143);
    float ink = 0;
    if ((options & 1) && index == 0) {
        const uint4 places = uint4(1000, 100, 10, 1);
        [unroll] for (uint i = 0; i < 4; ++i)
            ink += glyph(at - float2(-.123 + i * .062, 0), size, date.x / places[i] % 10);
        ink += glyph(at - float2(.142, .001), suffix, 17); // 년
    } else if ((options & 2) && index == ((options & 1) ? 1 : 0)) {
        ink += glyph(at - float2(-.197, 0), size, date.y / 10);
        ink += glyph(at - float2(-.135, 0), size, date.y % 10);
        ink += glyph(at - float2(-.052, .001), suffix, 18); // 월
        ink += glyph(at - float2(.049, 0), size, date.z / 10);
        ink += glyph(at - float2(.111, 0), size, date.z % 10);
        ink += glyph(at - float2(.194, .001), suffix, 19); // 일
    } else {
        ink = glyph(at, float2(.365, .133), 10 + min(date.w, 6));
    }
    const float surround = .104 - .22 * at.y + noise * .010;
    float metal = lerp(background, surround, mask(edge));
    metal += (.065 - .74 * at.y) * mask(edge) * (1 - mask(edge + .004));
    metal = lerp(metal, .071 - .18 * at.y + noise * .007, mask(edge + .009));
    return lerp(metal * float3(.97, 1, 1.025), float3(.74, .76, .71), saturate(ink));
}

float flipAngle(float progress) {
    const float pi = 3.14159265;
    const float landing = .86;
    if (progress < landing) {
        const float t = progress / landing;
        return pi * t * t * (2.35 - 1.35 * t);
    }
    const float rebound = saturate((progress - landing) / (1 - landing));
    return pi - .115 * sin(pi * rebound) * (1 - rebound);
}

float3 widgetFace(float2 p, uint digit, float shade) {
    const float3 base = p.y < 0 ? float3(.22, .24, .26) : float3(.145, .177, .192);
    const float ink = glyph(p + float2(0, .012), float2(.326, .58), digit);
    const float3 paper = float3(.93, .96, .96);
    return lerp(base, paper, ink) * shade;
}

float3 widgetClock(float2 p) {
    const float3 panel = float3(16, 37, 45) / 255.0;
    const float3 trim = float3(.33, .39, .42);
    if (abs(p.x) < .11) {
        const float dot = length(float2(p.x, abs(p.y) - .072)) - .025;
        return lerp(panel, float3(.66, .75, .77), mask(dot));
    }
    const bool hours = p.x < 0;
    const float distance = abs(p.x);
    const bool outer = distance > .5895;
    const float2 local = float2(p.x - (hours ? -1 : 1) * (outer ? .818 : .361), p.y);
    const bool tens = hours ? outer : !outer;
    const uint oldTime = hours ? hourText(beforeTime.x) : beforeTime.y;
    const uint newTime = hours ? hourText(afterTime.x) : afterTime.y;
    const uint oldDigit = tens ? oldTime / 10 : oldTime % 10;
    const uint newDigit = tens ? newTime / 10 : newTime % 10;
    const float outerEdge = rim(local, float2(.211, .355), .061);
    const float tile = rim(local, float2(.201, .345), .053);
    const float shadow = 1 - smoothstep(0, .026, rim(local - float2(0, .018), float2(.219, .36), .065));
    float3 color = panel * (1 - .48 * shadow);
    color = lerp(color, trim, mask(outerEdge));
    const bool flipping = oldDigit != newDigit && phase < 1;
    const uint stillDigit = flipping && local.y > 0 && phase < .53 ? oldDigit : newDigit;
    float3 face = widgetFace(local, stillDigit, 1);
    color = lerp(color, face, mask(tile));
    color = lerp(color, float3(.065, .080, .088), mask(tile) * (1 - smoothstep(.002, .007, abs(local.y))));
    if (flipping) {
        const float angle = flipAngle(phase);
        const float cosine = cos(angle), lift = sin(angle);
        const float reach = .345 * abs(cosine) / (1 - .345 * lift / 2.55);
        const float edgeY = abs(local.y) / max(.002, abs(cosine) + abs(local.y) * lift / 2.55);
        const float2 flap = float2(local.x * (1 - edgeY * lift / 2.55), cosine >= 0 ? -edgeY : edgeY);
        const float side = cosine >= 0 ? step(local.y, 0) : step(0, local.y);
        const float coverage = side * mask(abs(local.y) - reach) *
            mask(rim(flap, float2(.201, .345), .053)) * mask(abs(local.x) - .205);
        face = widgetFace(flap, cosine >= 0 ? oldDigit : newDigit, .59 + .41 * abs(cosine));
        color = lerp(color, face, coverage);
    }
    return color;
}

float4 pixel(Vertex input) : SV_Target {
    const float2 screen = (input.uv - .5) * relativeSize;
    if (options & 16) return float4(widgetClock(screen), 1);
    const bool withCalendar = (options & 7) != 0;
    const float2 p = screen - float2(0, withCalendar ? .093 : 0);
    const float noise = frac(dot(floor(input.position.xy), float2(.754877666, .56984029))) - .5;
    const float background = .013 + .024 * exp(-1.5 * dot(screen, screen)) + noise * .004;
    if (withCalendar && abs(screen.y + .523) <= .072)
        return float4(calendar(float2(screen.x, screen.y + .523), noise, background), 1);
    const float caseBorder = rim(p, float2(1.025, .478), .139);
    float color = background;
    color *= 1 - .67 * mask(caseBorder - .030);
    const float body = .146 + .063 * saturate(.5 - p.y) - .036 * abs(p.x) + noise * .020;
    color = lerp(color, body, mask(caseBorder));
    color += (.16 - .22 * smoothstep(-.4, .45, p.y)) * mask(caseBorder) * (1 - mask(caseBorder + .012));
    color -= .034 * mask(caseBorder + .035) * (1 - mask(caseBorder + .052));

    const bool hours = p.x < 0;
    const float2 group = float2(abs(p.x) - .515, p.y - .006);
    const float pocket = rim(group, float2(.447, .403), .061);
    color = lerp(color, .094, mask(pocket - .008));
    color = lerp(color, .028 - .016 * saturate(.5 - p.y), mask(pocket + .003));

    const bool tens = hours ? group.x > 0 : group.x < 0;
    const float2 local = float2((group.x + (group.x < 0 ? .218 : -.218)) * (hours ? -1 : 1), group.y);
    const uint oldTime = hours ? hourText(beforeTime.x) : beforeTime.y;
    const uint newTime = hours ? hourText(afterTime.x) : afterTime.y;
    const uint oldDigit = tens ? oldTime / 10 : oldTime % 10;
    const uint newDigit = tens ? newTime / 10 : newTime % 10;

    const float tile = rim(local, float2(.205, .365), .047);
    color = lerp(color, .053, mask(rim(local - float2(0, .016), float2(.206, .368), .047)));
    float faceColor = plate(local, newDigit, 1);
    float movingCoverage = 0;
    float movingColor = 0;
    if (oldDigit != newDigit && phase < 1) {
        const float angle = flipAngle(phase);
        const float tilt = cos(angle);
        const float lift = sin(angle);
        const float reach = .365 * abs(tilt) / (1 - .365 * lift / 2.55);
        const float shadow = lift * saturate(1 - abs(local.y - .045) / (.09 + .14 * lift));
        faceColor = plate(local, local.y < 0 || phase >= .86 ? newDigit : oldDigit, 1 - .34 * shadow);

        // Invert the perspective projection of the flap about the center hinge.
        const float fromHinge = abs(local.y) / max(.001, abs(tilt) + abs(local.y) * lift / 2.55);
        const float2 turned = float2(local.x * (1 - fromHinge * lift / 2.55), local.y < 0 ? -fromHinge : fromHinge);
        const float turnedEdge = rim(turned, float2(.205, .365), .047);
        const float inSlot = mask(abs(local.x) - .216);
        const float visibleSide = tilt >= 0 ? step(local.y, 0) : step(0, local.y);
        const float faceCoverage = mask(turnedEdge) * visibleSide * mask(abs(local.y) - reach) * inSlot;
        const float shade = .50 + (tilt > 0 ? .50 : .44) * abs(tilt) + .11 * lift;
        const float edge = mask(abs(abs(local.y) - reach) - (.002 + .008 * lift)) *
                           mask(abs(local.x) - .202) * visibleSide * lift;
        movingCoverage = max(faceCoverage, edge);
        movingColor = plate(turned, tilt > 0 ? oldDigit : newDigit, shade) + .16 * edge;
    }
    color = lerp(color, faceColor + noise * .009, mask(tile));
    color += .069 * mask(tile) * (1 - mask(tile + .003)) * saturate(.50 - local.y);
    color = lerp(color, .012, mask(tile) * (1 - smoothstep(.002, .005, abs(local.y))));
    color += mask(tile) * .036 * (1 - smoothstep(.001, .003, abs(local.y - .008)));
    color = lerp(color, movingColor, movingCoverage);

    const float2 hinge = float2(abs(local.x) - .201, local.y);
    const float pin = rim(hinge, float2(.016, .050), .008);
    const float metal = .028 + .21 * exp(-pow((hinge.x + .003) / .006, 2)) * (1 - smoothstep(.030, .052, abs(hinge.y)));
    color = lerp(color, metal, mask(pin));
    const float dotShape = length(float2(p.x, abs(p.y) - .083)) - .025;
    color = lerp(color, .05, mask(dotShape - .005));
    color = lerp(color, .78, mask(dotShape));
    return float4(color * float3(.97, 1, 1.025), 1);
}
