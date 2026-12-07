"""Runtime-only pruning of the authored masonry neighbor search."""


def prune_maintenance_neighbors(source):
    """Skip a neighbor only when its enclosing rectangle cannot beat the winner."""
    start = source.index('float4 maintenance(')
    head, body = source[:start], source[start:]
    anchor = 'float col=floor(x)+i;'
    expected = (
        anchor, 'float best=-100;', '[unroll] for(int j=-1;j<=1;++j) {',
        '[unroll] for(int i=-1;i<=1;++i) {', 'if(edge>best) {',
        'float lo=col+(hash(float2(col,row))-.5)*.70+(noise(float2(p.y*1.5,col+row*7))-.5)*.055;',
        'float hi=col+1+(hash(float2(col+1,row))-.5)*.70+(noise(float2(p.y*1.5,col+1+row*7))-.5)*.055;',
        'float bottom=row+(hash(float2(row,53))-.5)*.40;',
        'float top=row+1+(hash(float2(row+1,53))-.5)*.40;',
        'bottom+=(noise(float2(p.x*.7,row+53))-.5)*.11;',
        'top+=(noise(float2(p.x*.7,row+54))-.5)*.11;',
    )
    if any(body.count(fragment) != 1 for fragment in expected):
        raise RuntimeError('Authored maintenance layout changed; recheck its bounds')
    # Original boundaries vary by at most .35 + .0275 in X and .20 + .055 in Y.
    # Splitting, inset, rounding, clipping and erosion only shrink that rectangle.
    # The small outward padding also covers floating-point rounding. Start at
    # the central candidate so a useful bound is available to reject neighbors.
    # Equal scores still select the first candidate in the authored traversal.
    body = body.replace('float best=-100;', 'float best=-100; int bestOrder=9;')
    body = body.replace('[unroll] for(int j=-1;j<=1;++j) {',
                        '[unroll] for(int r=0;r<3;++r) { int j=r==0 ? 0 : (r==1 ? -1 : 1);')
    body = body.replace('[unroll] for(int i=-1;i<=1;++i) {',
                        '[unroll] for(int c=0;c<3;++c) { int i=c==0 ? 0 : (c==1 ? -1 : 1);')
    body = body.replace('if(edge>best) {', 'if(edge>best || (edge==best && order<bestOrder)) { bestOrder=order;')
    return head + body.replace(anchor, anchor + '''
       int order=(j+1)*3+i+1;
       float2 enclosing = float2(.878, .756) - abs(float2(x-col-.5, p.y-row-.5));
       [branch] if (min(enclosing.x, enclosing.y) < best) continue;''')
