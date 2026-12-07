"""Plan sparse, surface-supported hive branches in landblock centimetres."""
import heapq
import math

def interpolate(a, b, t):
    return tuple(x+(y-x)*t for x,y in zip(a,b))


class GroundPlan:
    """Nodes are samples of the fitted playing surface, including its holes."""
    def __init__(self, surfaces, kind, links, openings=None):
        self.surfaces = surfaces
        self.kind = kind
        self.links = links
        self.openings = openings
        self.nodes = {}
        for x,y in sorted({(x//4,y//4) for role,x,y in surfaces.bins if role == kind}):
            xy = (x*200.+100., y*200.+100.)
            if hit := surfaces.sample(kind, *xy):
                self.nodes[xy] = hit
        self.edges = {}
        self.clear_edges = {}

    def supports(self, a, b):
        if a[2] != b[2]:
            if b[2] not in self.links.get(a[2], ()):
                return False
            if self.openings is not None:
                boxes=self.openings.get((a[2],b[2]),())
                if not any(all(min(a[0][i],b[0][i])<=hi[i]+5. and max(a[0][i],b[0][i])>=lo[i]-5.
                               for i in (0,1)) for lo,hi in boxes):
                    return False
        return abs(b[0][2]-a[0][2]) < 35.+1.1*math.dist(a[0][:2], b[0][:2])

    def hits(self, points, radius):
        found = []
        for i,xy in enumerate(points):
            a, b = points[max(0,i-1)], points[min(len(points)-1,i+1)]
            dx,dy = b[0]-a[0], b[1]-a[1]
            length = math.hypot(dx,dy)
            if length < .001:
                return []
            hit = self.surfaces.sample(self.kind, *xy)
            if not hit or (found and not self.supports(found[-1], hit)):
                return []
            for side in (-radius,radius):
                shoulder = self.surfaces.sample(self.kind, xy[0]-dy/length*side, xy[1]+dx/length*side)
                if not shoulder or not self.supports(hit, shoulder):
                    return []
            found.append(hit)
        return found

    def neighbors(self, node):
        if node not in self.edges:
            options = []
            for dx in (-200.,0.,200.):
                for dy in (-200.,0.,200.):
                    other = (node[0]+dx,node[1]+dy)
                    if other == node or other not in self.nodes:
                        continue
                    key=tuple(sorted((node,other)))
                    if key not in self.clear_edges:
                        probes=[interpolate(node,other,i/16.) for i in range(17)]
                        self.clear_edges[key]=bool(self.hits(probes, 22. if self.kind=="crown" else 14.))
                    if self.clear_edges[key]:
                        options.append(other)
            self.edges[node] = options
        return self.edges[node]

    def shortest(self, start, targets, guide):
        costs, parents, queue = {start:0.}, {}, [(0.,start)]
        while queue:
            cost, node = heapq.heappop(queue)
            if cost != costs[node]:
                continue
            if node in targets:
                path = [node]
                while path[-1] != start:
                    path.append(parents[path[-1]])
                return path[::-1]
            for other in self.neighbors(node):
                weight = 1.+min(2.5, math.dist(other, guide)/850.)*.55
                if self.kind == "floor":
                    # Favour the room's banks and keep the walk between mouths open.
                    weight *= .65 if self.nodes[other][1][2] < .96 else 1.
                distance = cost+math.dist(node,other)*weight
                if distance < costs.get(other,math.inf):
                    costs[other], parents[other] = distance,node
                    heapq.heappush(queue,(distance,other))
        return []

    def reachable_nodes(self, point, nodes, radius):
        for node in sorted(nodes,key=lambda p:math.dist(p,point)):
            if math.dist(node,point)>355.:
                break
            if math.dist(node,point)<1. or self.smooth([point,node],radius):
                yield node

    def smooth(self, controls, radius):
        clean = [controls[0]]
        for p in controls[1:]:
            if math.dist(p,clean[-1]) > 1.:
                clean.append(p)
        if len(clean) < 2:
            return []
        # Chaikin corners stay inside the neighbouring segments' triangle.
        # Validate the entire ribbon on real geometry, including after smoothing.
        for passes,cut in ((3,.25),(2,.25),(1,.16),(1,.07)):
            points = clean
            for _ in range(passes):
                points = [points[0], *(p for a,b in zip(points,points[1:]) for p in
                                       (interpolate(a,b,cut), interpolate(a,b,1.-cut))), points[-1]]
            line = [points[0]]
            for a,b in zip(points,points[1:]):
                n = max(1,math.ceil(math.dist(a,b)/20.))
                line.extend(interpolate(a,b,i/n) for i in range(1,n+1))
            # Even spacing avoids tiny rings on a sharp change of slope.
            spaced = [line[0]]
            for p in line[1:-1]:
                if math.dist(p,spaced[-1]) >= 13. and math.dist(p,line[-1]) > 5.:
                    spaced.append(p)
            if hits := self.hits(spaced+[line[-1]], radius):
                return hits
        return []

    def routes(self, anchors, radius):
        if len(self.nodes) < 2:
            return [], set()
        nodes = sorted(p for p in self.nodes if all(self.surfaces.sample(self.kind,p[0]+x,p[1]+y)
                       for x,y in ((radius,0),(-radius,0),(0,radius),(0,-radius))))
        if len(nodes)<2:
            return [], set()
        # Separate surface islands before choosing a trunk. A hole or a stacked
        # gallery can disconnect the roof even though the room itself connects.
        remaining=set(nodes)
        entries={p:next(self.reachable_nodes(p,nodes,radius),None) for p in anchors}
        islands=[]
        for seed in nodes:
            if seed not in remaining:
                continue
            remaining.remove(seed)
            island=[seed]
            for node in island:
                for other in self.neighbors(node):
                    if other in remaining:
                        remaining.remove(other)
                        island.append(other)
            if len(island)<3:
                continue
            inside=set(island)
            tips=[p for p,node in entries.items() if node in inside]
            if not tips and len(island)<6:
                continue
            islands.append((tips,sorted(island)))
        # Keep one trunk. Do not sprout unrelated gills on every isolated lid.
        if not islands:
            return [],set()
        tips,island=max(islands,key=lambda item:(len(item[0]),len(item[1])))
        runs,ends=self.island_routes(tips,island,radius)
        if not runs and tips:
            # A bound mouth may sit on a sharp step. Prefer a supported bank
            # branch and report the unjoined mouth, keeping the aperture clear.
            for anchor in tips:
                runs,ends=self.island_routes([anchor],island,radius)
                if runs:
                    break
            if not runs:
                runs,ends=self.island_routes([],island,radius)
        return runs,ends

    def island_routes(self, anchors, nodes, radius):
        boundary = [p for p in nodes if len(self.neighbors(p)) < 8] or nodes
        tips = list(anchors)
        if not tips:
            tips.append(min(boundary))
        if len(tips) == 1:
            tips.append(max(boundary, key=lambda p:math.dist(tips[0],p)))
        first,last = max(((a,b) for i,a in enumerate(tips) for b in tips[i+1:]),key=lambda ab:math.dist(*ab))
        tips = [first,last]+[p for p in tips if p not in (first,last)]
        routes, joined = [], set()
        tree = {}
        for i,tip in enumerate(tips[1:]):
            # A bend away from the line of travel gives the main vessel a broad arc.
            dest = min(tree.values(),key=lambda p: math.dist(p,tip)) if tree else first
            dx,dy = tip[0]-dest[0],tip[1]-dest[1]
            length = max(1.,math.hypot(dx,dy))
            bow = min(length*.24,460.) * (1 if self.kind=="crown" else -1)
            guide = ((tip[0]+dest[0])*.5-dy/length*bow,(tip[1]+dest[1])*.5+dx/length*bow)
            ends = set(tree) if tree else set(self.reachable_nodes(dest,nodes,radius))
            if not ends:
                continue
            for start in self.reachable_nodes(tip,nodes,radius):
                path = self.shortest(start, ends, guide)
                if not path:
                    continue
                end = tree[path[-1]] if tree else dest
                controls = [tip,*path,end]
                if not tree and len(path)>2:
                    pivot = min(nodes,key=lambda p:math.dist(p,guide))
                    head = self.shortest(start,{pivot},guide)
                    tail = self.shortest(pivot,ends,guide)
                    if head and tail and not set(head[:-1]).intersection(tail):
                        controls = [tip,*head,*tail[1:],end]
                hits = self.smooth(controls,radius) or self.smooth([tip,*path,end],radius)
                if not hits:
                    # A junction's cheapest approach can round across a bank
                    # edge. Try another contact along the same finished trunk.
                    for alternate in sorted(ends-{path[-1]},key=lambda p:(math.dist(start,p),p))[:5]:
                        detour=self.shortest(start,{alternate},guide)
                        if detour:
                            end=tree[alternate] if tree else dest
                            hits=self.smooth([tip,*detour,end],radius)
                            if hits:
                                break
                if not hits or math.dist(hits[0][0],hits[-1][0]) < 80.:
                    continue
                routes.append(hits)
                joined.update((tip,end))
                # Branches join a point on the finished trunk, including its bow.
                for p,_,_ in hits:
                    node = (math.floor(p[0]/200)*200.+100., math.floor(p[1]/200)*200.+100.)
                    if node in self.nodes:
                        tree.setdefault(node,p[:2])
                break
        return routes,joined
